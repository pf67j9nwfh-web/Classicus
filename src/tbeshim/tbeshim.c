#include <sys/param.h>
#include <sys/sysctl.h>
/* Classicus TBE shim: makes TruBlueEnvironment (Classic) start on Mac OS X 10.5.
   Loaded through an LC_LOAD_DYLIB command that installer/machopatch.py adds to TruBlueEnvironment. */
#include <Carbon/Carbon.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <mach/mach.h>
#include <pthread.h>
#include <sys/stat.h>
#include <time.h>
#include <sys/time.h>


/* ---- settings: environment (only when run by root), then /Library/Classicus/shim.conf (KEY=VALUE lines) ---- */
#include <dlfcn.h>
#include <sys/syscall.h>
#include <fcntl.h>
/* TruBlueEnvironment is setuid root, so files whose name a user can choose or predict (the log, the control files in
   /tmp, the Apple Event relay's files) are opened as that user: settid(2) changes this thread's identity only. */
#ifndef SYS_settid
#define SYS_settid 285
#endif
static void cl_as_user(void) { if (getuid()) syscall(SYS_settid, getuid(), getgid()); }
static void cl_as_root(void) { if (getuid()) syscall(SYS_settid, (uid_t)-101, (gid_t)-101); }   /* KAUTH_UID_NONE */
static char cfg_buf[4096];
static const char *cfg_get(const char *k)
{
    static int loaded; const char *v = getuid() ? 0 : getenv(k); /* not from a user's environment: setuid */ char *p; size_t kl = strlen(k);
    if (v) return v;
    if (!loaded) { FILE *f = fopen("/Library/Classicus/shim.conf", "r"); loaded = 1;
        if (f) { size_t n = fread(cfg_buf, 1, sizeof cfg_buf - 1, f); cfg_buf[n] = 0; fclose(f); } }
    for (p = cfg_buf; *p; ) {
        char *e = strchr(p, '\n'); if (e) *e = 0;
        if (!strncmp(p, k, kl) && p[kl] == '=') { if (e) *e = '\n'; { static char out[512]; char *q = p + kl + 1; size_t n = e ? (size_t)(e - q) : strlen(q); if (n >= sizeof out) n = sizeof out - 1; memcpy(out, q, n); out[n] = 0; return out; } }
        if (e) { *e = '\n'; p = e + 1; } else break;
    }
    return NULL;
}

/* ---- Import rebinding (works on 10.4 and 10.5, with or without DYLD_INSERT_LIBRARIES) ----
   Each DYLD_INTERPOSE(repl, orig) registers {"_orig", repl}; at load time classicus_rebind() rewrites the main
   executable's (TruBlueEnvironment's) __la_symbol_ptr/__nl_symbol_ptr entries for "_orig" to point at repl.
   The shim's own calls to orig are bound separately and still reach the real function. */
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <mach-o/nlist.h>
#include <mach-o/getsect.h>
struct cl_rebind { const char *name; void *repl; };
#define DYLD_INTERPOSE(_repl, _orig) \
    __attribute__((used)) static struct cl_rebind _rb_##_orig __attribute__((section("__DATA,__cl_rebind"))) = { "_" #_orig, (void *)&_repl };
/* only: 0 = all hooks, else just these imports (each name followed by a space) */
static void classicus_rebind_image(const struct mach_header *mh, intptr_t slide, const char *only)
{
    const struct load_command *lc = (const struct load_command *)(mh + 1);
    const struct symtab_command *st = 0; const struct dysymtab_command *dy = 0;
    const struct segment_command *linkedit = 0, *segs[16]; int nseg = 0;
    struct cl_rebind *rb; unsigned long rbsize = 0, nrb, i, j, done = 0;
    Dl_info di;
    if (!dladdr((void *)&classicus_rebind_image, &di)) return;
    rb = (struct cl_rebind *)getsectdatafromheader((const struct mach_header *)di.dli_fbase, "__DATA", "__cl_rebind", &rbsize);
    if (!rb) return;
    {   /* getsectdatafromheader returns the section's vmaddr as linked; add the dylib's slide */
        const struct mach_header *sh = (const struct mach_header *)di.dli_fbase; uint32_t k;
        for (k = 0; k < _dyld_image_count(); k++) if (_dyld_get_image_header(k) == sh) { rb = (struct cl_rebind *)((char *)getsectdatafromheader(sh, "__DATA", "__cl_rebind", &rbsize) + _dyld_get_image_vmaddr_slide(k)); break; }
    }
    nrb = rbsize / sizeof *rb;
    for (i = 0; i < mh->ncmds; i++, lc = (const struct load_command *)((const char *)lc + lc->cmdsize)) {
        if (lc->cmd == LC_SYMTAB) st = (const struct symtab_command *)lc;
        else if (lc->cmd == LC_DYSYMTAB) dy = (const struct dysymtab_command *)lc;
        else if (lc->cmd == LC_SEGMENT) { const struct segment_command *sc = (const struct segment_command *)lc;
            if (!strcmp(sc->segname, "__LINKEDIT")) linkedit = sc; else if (nseg < 16) segs[nseg++] = sc; }
    }
    if (!st || !dy || !linkedit) { fprintf(stderr, "[classicus] rebind: no symtab\n"); return; }
    {
        const char *base = (const char *)(linkedit->vmaddr + slide - linkedit->fileoff);
        const struct nlist *syms = (const struct nlist *)(base + st->symoff);
        const char *strs = base + st->stroff;
        const uint32_t *ind = (const uint32_t *)(base + dy->indirectsymoff);
        int s;
        for (s = 0; s < nseg; s++) {
            const struct section *sec = (const struct section *)(segs[s] + 1);
            for (j = 0; j < segs[s]->nsects; j++, sec++) {
                uint32_t type = sec->flags & SECTION_TYPE, k, n;
                void **ptrs;
                if (type != S_LAZY_SYMBOL_POINTERS && type != S_NON_LAZY_SYMBOL_POINTERS) continue;
                ptrs = (void **)(sec->addr + slide); n = sec->size / sizeof(void *);
                for (k = 0; k < n; k++) {
                    uint32_t si = ind[sec->reserved1 + k]; const char *nm; unsigned long r;
                    if (si & (INDIRECT_SYMBOL_LOCAL | INDIRECT_SYMBOL_ABS)) continue;
                    nm = strs + syms[si].n_un.n_strx;
                    if (only) { char w[80]; snprintf(w, sizeof w, "%s ", nm); if (!strstr(only, w)) continue; }
                    for (r = 0; r < nrb; r++) if (!strcmp(nm, rb[r].name)) { ptrs[k] = rb[r].repl; done++; }
                }
            }
        }
    }
    fprintf(stderr, "[classicus] rebind: %lu pointer(s) redirected for %lu hook(s)%s%s\n", done, nrb, only ? ", " : "", only ? only : "");
}
static void classicus_rebind(void)
{
    uint32_t i;
    classicus_rebind_image(_dyld_get_image_header(0), _dyld_get_image_vmaddr_slide(0), 0);
    /* PrintCore (CPLAddPrinterToClassic, CPLSetDefaultPrinterInClassic) looks for LaserWriter 8 and its preferences with
       FindFolder(kClassicDomain), which 10.5 no longer knows, so no Mac OS X printer reached Mac OS 9 */
    for (i = 0; i < _dyld_image_count(); i++) if (strstr(_dyld_get_image_name(i), "/PrintCore.framework/"))
        classicus_rebind_image(_dyld_get_image_header(i), _dyld_get_image_vmaddr_slide(i), "_FindFolder _FSFindFolder ");
}

extern OSStatus CPSSetNotifications(UInt32 mask);

static OSStatus my_CPSSetNotifications(UInt32 mask)
{
    OSStatus e = CPSSetNotifications(mask);
    if (e) fprintf(stderr, "[classicus] CPSSetNotifications(0x%lx) = %ld -> forcing noErr\n", (unsigned long)mask, (long)e);
    return noErr;
}
DYLD_INTERPOSE(my_CPSSetNotifications, CPSSetNotifications)


/* ---- Host PSN translation ----
   TBE and Mac OS 9 index their process tables with bits 16-24 of a PSN's low word: 10.4 hands out (n << 17) | 1, one even
   slot each. 10.5's look like 0x1f01f ((n << 12) | n), so a dozen processes shared slots 0-3 ("CPS PSN is already in
   use"), and when the front process sat in an odd one (n = 0x10-0x1f, 0x30-0x3f, ..., as at login) Mac OS 9 stopped at the
   end of startup. TBE and Mac OS 9 see a PSN of ours for each host process instead, translated back on the way out:
   (generation << 25) | (slot << 17) | 1, a slot being reused once its process is gone. (The number can't be computed
   from 10.5's, which only ever grows: after some 215 program launches since the Mac started, the front process's slot was
   past what Mac OS 9 can take and Classic hung at the end of its startup.) Our Mac OS 9 children have generation 0 and slots
   0x20-0x7f; host processes slots 1-0x1f, then 0x80-0xbf. */
#define CL_HSLOTS 0xc0
static struct { UInt32 host, mac; unsigned long used; } cl_hslot[CL_HSLOTS]; static pthread_mutex_t cl_hsm = PTHREAD_MUTEX_INITIALIZER;
static UInt32 cl_h2m(UInt32 low)
{
    static unsigned long tick; static UInt32 gen; UInt32 n = low >> 12, r; int i, pass, best = -1;
    if (!n || (low & 0xfff) != (n & 0xfff)) return low;
    pthread_mutex_lock(&cl_hsm); tick++;
    for (i = 1; i < CL_HSLOTS; i++) if (cl_hslot[i].host == low) { cl_hslot[i].used = tick; r = cl_hslot[i].mac; pthread_mutex_unlock(&cl_hsm); return r; }
    for (pass = 0; pass < 3 && best < 0; pass++)   /* a free slot; else the least recently used one of a process that is gone; else of any */
        for (i = 1; i < CL_HSLOTS; i++) {
            ProcessSerialNumber p = {0, 0}; pid_t pid = 0;
            if (i == 0x20) i = 0x80;
            p.lowLongOfPSN = cl_hslot[i].host;
            if (pass == 0) { if (!cl_hslot[i].host) { best = i; break; } continue; }
            if (pass == 1 && GetProcessPID(&p, &pid) == noErr && pid > 0) continue;
            if (best < 0 || cl_hslot[i].used < cl_hslot[best].used) best = i;
        }
    if (++gen > 0x3f) gen = 1;
    cl_hslot[best].host = low; cl_hslot[best].used = tick; r = cl_hslot[best].mac = (gen << 25) | ((UInt32)best << 17) | 1;
    pthread_mutex_unlock(&cl_hsm); return r;
}
static UInt32 cl_m2h(UInt32 low)
{
    int i = (low >> 17) & 0xff;
    return (low & 0x1ffff) == 1 && (low >> 25) && i < CL_HSLOTS && cl_hslot[i].mac == low ? cl_hslot[i].host : low;
}
/* a call's PSN argument (a pointer, or 0), as the host wants it: points a at a translated copy */
#define CL_PSN_IN(a) ProcessSerialNumber a##_h; if ((unsigned long)(a) > 0x1000) { a##_h = *(const ProcessSerialNumber *)(a); \
    if (!a##_h.highLongOfPSN) a##_h.lowLongOfPSN = cl_m2h(a##_h.lowLongOfPSN); a = (long)&a##_h; }
static void cl_psn_out(long a) { ProcessSerialNumber *p = (ProcessSerialNumber *)a; if ((unsigned long)a > 0x1000 && !p->highLongOfPSN) p->lowLongOfPSN = cl_h2m(p->lowLongOfPSN); }
extern long CPSGetCurrentProcess(long,long,long,long,long,long,long,long);
static long cl_CPSGetCurrentProcess(long a,long b,long c,long d,long e,long f,long g,long h)
{ long r = CPSGetCurrentProcess(a,b,c,d,e,f,g,h); if (r == 0) cl_psn_out(a); return r; }
DYLD_INTERPOSE(cl_CPSGetCurrentProcess, CPSGetCurrentProcess)

/* Leopard stubs CPSRegisterChild (returns kCGErrorNotImplemented = 1006). TBE registers the
   Blue Box ('APPL'/'bbox') and later each Mac OS 9 app as child processes. Milestone 1: make every
   child the TBE process itself (single-process Classic, like TBE's own 0x1cc branch).
   PPC ABI: args 1-8 in r3-r10, args 9-12 on the stack at 0x38..0x44. */
extern OSStatus CPSRegisterChild(ProcessSerialNumber *outPSN, const ProcessSerialNumber *parent,
    UInt32 a3, UInt32 flags, const char *name, UInt32 nameLen, OSType type, OSType creator,
    ProcessSerialNumber *outPSN2, UInt32 *out1, UInt32 *out2, UInt32 *out3);

static UInt32 cl_add_kid(OSType type, OSType creator, const char *path, UInt32 plen);
static OSStatus my_CPSRegisterChild(ProcessSerialNumber *outPSN, const ProcessSerialNumber *parent,
    UInt32 a3, UInt32 flags, const char *name, UInt32 nameLen, OSType type, OSType creator,
    ProcessSerialNumber *outPSN2, UInt32 *out1, UInt32 *out2, UInt32 *out3)
{
    OSStatus e = CPSRegisterChild(outPSN, parent, a3, flags, name, nameLen, type, creator, outPSN2, out1, out2, out3);
    ProcessSerialNumber me = {0, 0};
    if (e != 1006 /* kCGErrorNotImplemented: only 10.5+ */) {
        fprintf(stderr, "[classicus] CPSRegisterChild(name=\"%.*s\" type='%.4s' creator='%.4s') = %ld (native)\n",
            (int)(name ? nameLen : 0), name ? name : "", (char *)&type, (char *)&creator, (long)e);
        return e;
    }
    GetCurrentProcess(&me); cl_psn_out((long)&me);
    fprintf(stderr, "[classicus] CPSRegisterChild(name=\"%.*s\" type='%.4s' creator='%.4s' flags=0x%lx) = %ld (faked)\n",
        (int)(name ? nameLen : 0), name ? name : "", (char *)&type, (char *)&creator, (unsigned long)flags, (long)e);
    /* The Blue Box itself ('bbox' APPL) is TBE; every other child (the 'FNDR' Classic Support, each Mac OS 9 app)
       gets its own fake PSN so the Mac OS 9 Process Manager can tell them apart. */
    if (!(type == 'APPL' && creator == 'bbox')) { /* Tiger-style low word (index << 16 | 1): TBE's BALSetProcessID indexes its process table with bits 16..31. */
      me.highLongOfPSN = 0; me.lowLongOfPSN = cl_add_kid(type, creator, name, name ? nameLen : 0); }
    fprintf(stderr, "[classicus]   -> child PSN %lu.0x%lx\n", (unsigned long)me.highLongOfPSN, (unsigned long)me.lowLongOfPSN);
    if (outPSN) *outPSN = me;
    if (outPSN2 && outPSN2 != outPSN) *outPSN2 = me;
    if (out1) *out1 = 0;
    if (out2) *out2 = 0;
    if (out3) *out3 = 0;
    return noErr;
}
DYLD_INTERPOSE(my_CPSRegisterChild, CPSRegisterChild)


/* ---- Symbols TruBlueEnvironment imports that Mac OS X 10.5 no longer exports. ----
   installer/machopatch.py switches these imports to dynamic lookup so dyld finds them here. */

/* Private CF, removed in 10.5. Returns the next DST transition after 'at' (0 if none). */
__attribute__((visibility("default")))
CFAbsoluteTime _CFTimeZoneGetNextDSTSwitch(CFTimeZoneRef tz, CFAbsoluteTime at)
{
    if (!tz) return 0.0;
    static CFAbsoluteTime (*f)(CFTimeZoneRef, CFAbsoluteTime);
    if (!f) f = (CFAbsoluteTime (*)(CFTimeZoneRef, CFAbsoluteTime))dlsym(RTLD_DEFAULT, "CFTimeZoneGetNextDaylightSavingTimeTransition");
    return f ? f(tz, at) : 0.0;
}

/* Private CGS. Its partner CGSReleaseGenericObj is a deprecated no-op on 10.5, so retain is too. */
__attribute__((visibility("default")))
void *CGSRetainGenericObj(void *obj)
{
    return obj;
}


/* ---- BAL (Blue Abstraction Layer) hooks: TBE's table of host callbacks used by Mac OS 9. ----
   Table addresses are for TruBlueEnvironment from Classic-1840000~78 (Mac OS X 10.4, md5 65ddf692...). */

static void dump_mem(const char *tag, unsigned long addr, unsigned long len)
{
    unsigned char buf[256]; vm_size_t got = 0; unsigned long i;
    if (len > sizeof buf) len = sizeof buf;
    if (vm_read_overwrite(mach_task_self(), addr, len, (vm_address_t)buf, &got) != KERN_SUCCESS) { fprintf(stderr, "[classicus] %s @0x%lx unreadable\n", tag, addr); return; }
    fprintf(stderr, "[classicus] %s @0x%lx:", tag, addr);
    for (i = 0; i < got; i++) { if (i % 16 == 0) fprintf(stderr, "\n   "); fprintf(stderr, " %02x", buf[i]); }
    fprintf(stderr, "\n    ascii: ");
    for (i = 0; i < got; i++) fputc(buf[i] >= 32 && buf[i] < 127 ? buf[i] : '.', stderr);
    fputc('\n', stderr);
}
typedef long (*bal_fn)(long, long, long, long, long, long, long, long);
/* Mac OS 9's current process: CurApName (low memory 0x910, Pascal string; TBE maps Mac OS 9's memory at 0) - tells
   which Mac OS 9 process a host call was made for */
static const char *cl_curapp(void)
{
    static char o[40]; unsigned char raw[32]; vm_size_t got = 0; unsigned i, n;
    if (vm_read_overwrite(mach_task_self(), 0x910, sizeof raw, (vm_address_t)raw, &got) != KERN_SUCCESS || !got) return "?";
    n = raw[0]; if (n > 31) n = 31; for (i = 0; i < n; i++) o[i] = (raw[i + 1] >= 32 && raw[i + 1] < 127) ? raw[i + 1] : '?'; o[n] = 0;
    return o;
}
static int cl_nprobe; static unsigned long cl_pzone, cl_paddr[16];
/* "!stack": the threads that run on a Mac OS 9 stack: registers and the top of the stack */
#include <mach/ppc/thread_status.h>
static void cl_os9_stack(const char *why)
{
    thread_act_array_t th; mach_msg_type_number_t n, i;
    if (task_threads(mach_task_self(), &th, &n)) return;
    for (i = 0; i < n; i++) {
        ppc_thread_state_t st; mach_msg_type_number_t c = PPC_THREAD_STATE_COUNT; unsigned long w[160], k; vm_size_t got = 0; int m, sus;
        if (th[i] == mach_thread_self()) continue;
        sus = thread_suspend(th[i]) == 0;
        if (!thread_get_state(th[i], PPC_THREAD_STATE, (thread_state_t)&st, &c) && st.r1 > 0x1000 && st.r1 < 0x20000000) vm_read_overwrite(mach_task_self(), st.r1, sizeof w, (vm_address_t)w, &got);
        if (sus) thread_resume(th[i]);
        if (!got) continue;
        fprintf(stderr, "[stack] %s thread %d pc %08x lr %08x sp %08x\n", why, (int)i, st.srr0, st.lr, st.r1);
        for (k = 0; k < 160; k += 8) { fprintf(stderr, "[stack] "); for (m = 0; m < 8; m++) fprintf(stderr, " %08lx", w[k + m]); fputc(10, stderr); }
        { unsigned int *r = &st.r0; fprintf(stderr, "[stack] regs"); for (m = 0; m < 32; m++) fprintf(stderr, " %x", r[m]); fputc(10, stderr); }
    }
    vm_deallocate(mach_task_self(), (vm_address_t)th, n * sizeof *th);
}
/* "!watch ms": log every change of some Mac OS 9 low-memory globals for that long, with times */
static void *cl_watch_thread(void *arg)
{
    static const struct { unsigned long a; int n; const char *nm; } w[] = { {0x172,1,"MBState"}, {0x16e,4,"MBTicks"}, {0x14c,4,"EventQueue"},
        {0xa26,2,"TheMenu"}, {0xb54,4,"MenuDisable"}, {0x9d6,4,"WindowList"}, {0x9ee,2,"DragHook"}, {0xa64,4,"CurActivate"}, {0xa68,4,"CurDeactive"}, {0x828,4,"MTemp"}, {0x82c,4,"RawMouse"}, {0x830,4,"Mouse"}, {0x8cd,1,"CrsrBusy"}, {0x910,16,"CurApName"}, {0x144,2,"SysEvtMask"}, {0x5e0a2434,4,"RingWrite"}, {0x5e0a2438,4,"RingRead"}, {0x5e0a2188,1,"TBEbuttons"}, {0,0,0} };
    unsigned char old[24][16]; int i, k, first = 1; struct timeval t0, t; long lim = (long)arg;
    gettimeofday(&t0, 0);
    for (;;) { long ms; gettimeofday(&t, 0); ms = (t.tv_sec - t0.tv_sec) * 1000 + (t.tv_usec - t0.tv_usec) / 1000; if (ms > lim) break;
        for (i = 0; w[i].nm; i++) if (first || memcmp(old[i], (void *)w[i].a, w[i].n)) { char b[80] = ""; memcpy(old[i], (void *)w[i].a, w[i].n);
            for (k = 0; k < w[i].n; k++) sprintf(b + 2 * k, "%02x", old[i][k]);
            fprintf(stderr, "[watch] %5ld ticks %lx %s %s\n", ms, *(unsigned long *)0x16a, w[i].nm, b);
            if (w[i].a == 0x14c && *(unsigned long *)0x14c && cfg_get("CLASSICUS_WATCH_STACK")) cl_os9_stack("event queued");
            if (w[i].a == 0x14c) { unsigned long q = *(unsigned long *)0x14c; int g = 0; unsigned char e[24]; vm_size_t got;   /* qLink, qType, what, message, when, where, modifiers */
                while (q && g++ < 6 && vm_read_overwrite(mach_task_self(), q, 22, (vm_address_t)e, &got) == KERN_SUCCESS) {
                    fprintf(stderr, "[watch]       event what %d message %08lx when %lx at v%d h%d modifiers %04x\n", *(short *)(e + 6), *(unsigned long *)(e + 8), *(unsigned long *)(e + 12), *(short *)(e + 16), *(short *)(e + 18), *(unsigned short *)(e + 20)); q = *(unsigned long *)e; } } }
        first = 0; usleep(50); }
    fprintf(stderr, "[watch] end\n"); return 0;
}
static volatile int bal_window;
static bal_fn orig_ReportMiscError, orig_EnablerVersionCheck, orig_ShutDown, orig_ReStart;
static long hk_ReportMiscError(long a, long b, long c, long d, long e, long f, long g, long h)
{ fprintf(stderr, "[classicus] BALReportMiscError(%ld / 0x%lx, 0x%lx, 0x%lx, 0x%lx)\n", a, a, b, c, d); dump_mem("arg1", a, 128); dump_mem("arg2", b, 64); return orig_ReportMiscError(a,b,c,d,e,f,g,h); }
static long hk_EnablerVersionCheck(long a, long b, long c, long d, long e, long f, long g, long h)
{ fprintf(stderr, "[classicus] BALEnablerVersionCheck(0x%lx, 0x%lx)\n", a, b); return orig_EnablerVersionCheck(a,b,c,d,e,f,g,h); }
static long hk_ShutDown(long a, long b, long c, long d, long e, long f, long g, long h)
{ fprintf(stderr, "[classicus] BALShutDown(0x%lx)\n", a); return orig_ShutDown(a,b,c,d,e,f,g,h); }
static long hk_ReStart(long a, long b, long c, long d, long e, long f, long g, long h)
{ fprintf(stderr, "[classicus] BALReStart(0x%lx)\n", a); return orig_ReStart(a,b,c,d,e,f,g,h); }
/* Mac OS 9's video driver asks where the screen is (BALVDStatusGetBaseAddr / BALVIStatusGetBaseAddr) */
static bal_fn orig_VDGetBase, orig_VIGetBase;
static long hk_VDGetBase(long a, long b, long c, long d, long e, long f, long g, long h)
{ long r = orig_VDGetBase(a,b,c,d,e,f,g,h); static int n; if (n++ < 20) fprintf(stderr, "[classicus] BALVDStatusGetBaseAddr(0x%lx) = %ld -> 0x%lx\n", a, r, b ? *(unsigned long *)b : 0); return r; }
static long hk_VIGetBase(long a, long b, long c, long d, long e, long f, long g, long h)
{ long r = orig_VIGetBase(a,b,c,d,e,f,g,h); static int n; if (n++ < 20) fprintf(stderr, "[classicus] BALVIStatusGetBaseAddr(0x%lx) = %ld -> 0x%lx\n", a, r, b ? *(unsigned long *)b : 0); return r; }

static void hook_slot(unsigned long slot, unsigned long expect, void *repl, bal_fn *orig, const char *name)
{
    bal_fn *p = (bal_fn *)slot;
    if ((unsigned long)*p != expect) { fprintf(stderr, "[classicus] %s slot 0x%lx = 0x%lx (expected 0x%lx), not hooked\n", name, slot, (unsigned long)*p, expect); return; }
    *orig = *p; *p = (bal_fn)repl;
}

/* BALDiskGetStartupDiskFromPrefs reads CFPreferencesCopyValue(key=0x5e0997f4, app=0x5e099804,
   user=**0x5e0986e0, host=**0x5e0986dc); dict keys 0x5e099814, 0x5e099824 (runtime CFStrings in __bss). */
static bal_fn orig_GetStartupDiskFromPrefs;
static long hk_GetStartupDiskFromPrefs(long a, long b, long c, long d, long e, long f, long g, long h)
{
    return orig_GetStartupDiskFromPrefs(a,b,c,d,e,f,g,h);
}

/* ---- Mac OS 9 debug console: BALDebug_* (C string / hex / dec / newline) and BALDebugStr (Pascal). ---- */
static char dbg_line[1024]; static int dbg_len;
static int dbg_rate_n; static time_t dbg_rate_t;
static void dbg_put(const char *s) { while (*s && dbg_len < (int)sizeof dbg_line - 1) dbg_line[dbg_len++] = *s++; }
static void dbg_flush(void)
{
    time_t now = time(0);
    if (now != dbg_rate_t) { dbg_rate_t = now; dbg_rate_n = 0; }
    dbg_line[dbg_len] = 0;
    if (++dbg_rate_n <= 5) fprintf(stderr, "[os9] %s\n", dbg_line);
    dbg_len = 0;
}
static void read_cstr(unsigned long a, char *out, int max)
{
    vm_size_t got = 0; int i;
    out[0] = 0;
    if (vm_read_overwrite(mach_task_self(), a, max - 1, (vm_address_t)out, &got) != KERN_SUCCESS) { snprintf(out, max, "<%lx?>", a); return; }
    out[got] = 0; for (i = 0; out[i]; i++) if ((unsigned char)out[i] < 32 && out[i] != '\t') out[i] = ' ';
}
static bal_fn o_dcs, o_dhex, o_ddec, o_dnl, o_dstr;
static long h_dcs(long a,long b,long c,long d,long e,long f,long g,long h){ char t[256]; read_cstr(a,t,sizeof t); dbg_put(t); return o_dcs(a,b,c,d,e,f,g,h); }
static long h_dhex(long a,long b,long c,long d,long e,long f,long g,long h){ char t[16]; snprintf(t,sizeof t,"%lx",a); dbg_put(t); return o_dhex(a,b,c,d,e,f,g,h); }
static long h_ddec(long a,long b,long c,long d,long e,long f,long g,long h){ char t[16]; snprintf(t,sizeof t,"%ld",a); dbg_put(t); return o_ddec(a,b,c,d,e,f,g,h); }
static long h_dnl(long a,long b,long c,long d,long e,long f,long g,long h){ dbg_flush(); return o_dnl(a,b,c,d,e,f,g,h); }
static long h_dstr(long a,long b,long c,long d,long e,long f,long g,long h){ char t[260]; unsigned n; read_cstr(a,t,sizeof t); n=(unsigned char)t[0]; t[n+1<sizeof t?n+1:sizeof t-1]=0; fprintf(stderr,"[os9 DebugStr] %s\n", t+1); return o_dstr(a,b,c,d,e,f,g,h); }

/* BALFSDispatch(selector, ParamBlockRec *pb, ...): log the Mac File Manager call and its ioResult.
   pb: ioTrap @6 (short), ioResult @16 (short), ioNamePtr @18, ioVRefNum @22 (short), ioDirID @48 (HFileParam). */
static bal_fn o_fsd; static int fsd_n; static int fsd_all = 1; static volatile int fsd_err_budget;   /* "!fslog N": log the next N failing host File Manager calls (vref_fix.h) */
static long h_fsd(long a,long b,long c,long d,long e,long f,long g,long h)
{
    long r = o_fsd(a,b,c,d,e,f,g,h);
    if (b && fsd_all && fsd_n++ < 400) {
        unsigned char *pb = (unsigned char *)b; char nm[64] = "";
        unsigned long np = *(unsigned long *)(pb + 18);
        if (np && np < 0x40000000) { unsigned n = *(unsigned char *)np; if (n > 60) n = 60; memcpy(nm, (char *)np + 1, n); nm[n] = 0; }
        fprintf(stderr, "[fs] sel=0x%lx trap=0x%04x ioResult=%d vref=%d dirID=%ld name='%s' ret=%ld\n", a,
            *(unsigned short *)(pb + 6), *(short *)(pb + 16), *(short *)(pb + 22), *(long *)(pb + 48), nm, r);
    }
    return r;
}

/* ---- host File Manager call log (CLASSICUS_HOSTFS_LOG=N: first N calls of each kind) ---- */
#include <sys/mount.h>
#include <sys/attr.h>
static int hfs_lim = -1;
static int hfs_on(int *n) { if (hfs_lim < 0) { const char *v = cfg_get("CLASSICUS_HOSTFS_LOG"); hfs_lim = v ? atoi(v) : 0; } return ++*n <= hfs_lim; }
static int fs_trace(OSErr e);
static OSStatus my_FSPathMakeRef(const UInt8 *p, FSRef *r, Boolean *d)
{ static int n; OSStatus e = FSPathMakeRef(p, r, d);
  if (hfs_on(&n) || fs_trace(e)) fprintf(stderr, "[host] FSPathMakeRef(\"%s\") = %ld\n", p, (long)e);
  if (p && strstr((const char *)p, "TruBlueEnvironment") && cfg_get("CLASSICUS_BT_TBEPATH") ) { unsigned long *fp = (unsigned long *)__builtin_frame_address(0); int i;
      for (i = 0; i < 14 && fp && ((unsigned long)fp & 3) == 0 && (unsigned long)fp > 0x1000; i++) { Dl_info di; unsigned long lr = fp[2];
          if (dladdr((void *)lr, &di) && di.dli_sname) fprintf(stderr, "    bt %2d %08lx %s+0x%lx\n", i, lr, di.dli_sname, lr - (unsigned long)di.dli_saddr);
          else fprintf(stderr, "    bt %2d %08lx %s\n", i, lr, di.dli_fname ? di.dli_fname : "?");
          fp = (unsigned long *)fp[0]; } }
  return e; }
DYLD_INTERPOSE(my_FSPathMakeRef, FSPathMakeRef)
static OSErr my_FSGetCatalogInfo(const FSRef *r, FSCatalogInfoBitmap w, FSCatalogInfo *ci, HFSUniStr255 *nm, FSSpec *sp, FSRef *par)
{ static int n; OSErr e = FSGetCatalogInfo(r, w, ci, nm, sp, par);
  if (hfs_on(&n) || fs_trace(e)) fprintf(stderr, "[host] FSGetCatalogInfo(bits=0x%lx) = %d -> vol=%d node=%lu\n", (unsigned long)w, e, (ci && (w & kFSCatInfoVolume)) ? ci->volume : 0, (ci && (w & kFSCatInfoNodeID)) ? (unsigned long)ci->nodeID : 0);
  if (sp && !e && cfg_get("CLASSICUS_SPEC_LOG")) fprintf(stderr, "[host]   FSGetCatalogInfo spec vref %d dir %ld\n", sp->vRefNum, (long)sp->parID); return e; }
DYLD_INTERPOSE(my_FSGetCatalogInfo, FSGetCatalogInfo)
static int my_statfs(const char *p, struct statfs *b)
{ static int n; int r = statfs(p, b);
  if (hfs_on(&n) || fs_trace(r)) fprintf(stderr, "[host] statfs(\"%s\") = %d -> on=%s from=%s fsid=%lx:%lx\n", p, r, r ? "" : b->f_mntonname, r ? "" : b->f_mntfromname, r ? 0 : (unsigned long)b->f_fsid.val[0], r ? 0 : (unsigned long)b->f_fsid.val[1]); return r; }
DYLD_INTERPOSE(my_statfs, statfs)
static int my_getattrlist(const char *p, void *al, void *buf, size_t sz, unsigned long opt)
{ static int n; int r = getattrlist(p, al, buf, sz, opt); struct attrlist *a = (struct attrlist *)al;
  if (hfs_on(&n) || fs_trace(r)) { fprintf(stderr, "[host] getattrlist(\"%s\", common=0x%lx vol=0x%lx dir=0x%lx file=0x%lx, sz=%lu) = %d", p, (unsigned long)a->commonattr, (unsigned long)a->volattr, (unsigned long)a->dirattr, (unsigned long)a->fileattr, (unsigned long)sz, r);
    if (!r) { unsigned long *w = (unsigned long *)buf, i; fprintf(stderr, " data:"); for (i = 0; i < sz / 4 && i < 9; i++) fprintf(stderr, " %08lx", w[i]); } fputc('\n', stderr); }
  return r; }
DYLD_INTERPOSE(my_getattrlist, getattrlist)


/* ---- Blue Box volume: on 10.4 CarbonCore maps vRefNum -1 to the volume set by _FSSetBlueBoxVolume(dev_t);
   10.5 still stores it but no longer maps it. We do the mapping for TBE's calls. ---- */
#include <sys/stat.h>
static long bb_dev = -1; static short bb_host = 0; static int bb_count;
static short bb_lookup(long dev)
{
    ItemCount k;
    for (k = 1; k < 64; k++) {
        FSVolumeRefNum v; HParamBlockRec pb; GetVolParmsInfoBuffer p; struct stat sb; char path[64];
        if (FSGetVolumeInfo(kFSInvalidVolumeRefNum, k, &v, kFSVolInfoNone, NULL, NULL, NULL)) break;
        memset(&pb, 0, sizeof pb); memset(&p, 0, sizeof p);
        pb.ioParam.ioVRefNum = v; pb.ioParam.ioBuffer = (Ptr)&p; pb.ioParam.ioReqCount = sizeof p;
        if (PBHGetVolParmsSync(&pb) || p.vMVersion < 3 || !p.vMDeviceID) continue;
        snprintf(path, sizeof path, "/dev/%s", (char *)p.vMDeviceID);
        if (!stat(path, &sb) && (long)sb.st_rdev == dev) return v;
    }
    return 0;
}
static int bb_fix(short *v, const char *who)
{
    if (*v != -1 || bb_dev == -1) return 0;
    if (!bb_host) { bb_host = bb_lookup(bb_dev); fprintf(stderr, "[classicus] Blue Box volume dev 0x%lx = host vRefNum %d\n", bb_dev, bb_host); }
    if (!bb_host) return 0;
    if (bb_count++ < 3) fprintf(stderr, "[classicus] %s: vRefNum -1 -> %d\n", who, bb_host);
    *v = bb_host; return 1;
}
static int hfs_log_vref(int s) { static int n; return s && hfs_on(&n); }
/* "!fslog N": log the next N failing host File Manager calls; "!fslog -N": the next N calls, failing or not.
   nsvErr (-35) is always logged (first 40). */
static volatile int fsd_trace_all;
static int fs_trace(OSErr e)
{
    static int n35;
    if (e == nsvErr && n35++ < 40) return 1;
    if (fsd_trace_all > 0) { fsd_trace_all--; return 1; }
    return e && fsd_err_budget > 0 && fsd_err_budget--;
}
/* name, directory and index of a File Manager parameter block, for the host-call log */
static const char *cl_pbdesc(void *pb)
{
    static char out[160]; char nm[70] = ""; unsigned char raw[64]; vm_size_t got = 0;
    unsigned long np = *(unsigned long *)((char *)pb + 18);   /* not a name in every kind of block: read it safely */
    if (np > 0x1000 && vm_read_overwrite(mach_task_self(), np, sizeof raw, (vm_address_t)raw, &got) == KERN_SUCCESS && got) {
        unsigned n = raw[0], i; if (n > got - 1) n = got - 1; if (n > 63) n = 63;
        for (i = 0; i < n; i++) nm[i] = (raw[i + 1] >= 32 && raw[i + 1] < 127) ? raw[i + 1] : '?';
        nm[n] = 0;
    }
    snprintf(out, sizeof out, "<%s> name '%s' index %d dirID %ld", cl_curapp(), nm, *(short *)((char *)pb + 28), *(long *)((char *)pb + 48));
    return out;
}
/* 10.5 reports bSupportsExtendedFileSecurity (bit 28, ACLs) in vMExtendedAttributes; 10.4 doesn't. Mac OS 9's
   QuickTime 5 takes a different path for such volumes and fails to open movies with "no such volume" (-35).
   Hide the bit (CLASSICUS_KEEP_ACL_BIT=1 keeps it). */
static void cl_fix_volparms(void *pb, OSErr e)
{
    const char *k = cfg_get("CLASSICUS_KEEP_ACL_BIT");
    HIOParam *io = (HIOParam *)pb; GetVolParmsInfoBuffer *b = (GetVolParmsInfoBuffer *)io->ioBuffer;
    if (e || !b || (k && atoi(k)) || io->ioActCount < 24) return;
    b->vMExtendedAttributes &= ~(1UL << 28);
}
#include "vref_fix.h"
/* "Use the Mac OS 9 Finder" (Apple's hidden preference UseRealFinder). Mac OS 9 would then launch "Finder" instead of Classic
   Support, but Classic's list of programs that must not run ('disl' 1 in the Classic and System files, checked by the Process
   Manager at 0x1772c of its PEF) has the Finder on it, so all one gets is system error 41, on 10.4 too. And even when it is
   allowed, a Finder in Classic Support's place gets no events, and nobody calls BALDoServiceRequests, which is Classic Support's
   job (it closes the startup window and brings Mac OS X's requests). So: TBE is told that the preference is off, Classic Support
   runs as always, and the Finder is started beside it, like an application.
   Here: take the Finder off the list as Mac OS 9 reads it. The files stay as they are. Entries: 50 bytes, type, creator, two
   versions, name. */
#define CL_FINDER_KEY CFSTR("UseRealFinder")
static int cl_real_finder(void)
{
    CFPropertyListRef v; int n = 0;
    CFPreferencesSynchronize(CFSTR("com.apple.Classic"), kCFPreferencesCurrentUser, kCFPreferencesCurrentHost);
    v = CFPreferencesCopyValue(CL_FINDER_KEY, CFSTR("com.apple.Classic"), kCFPreferencesCurrentUser, kCFPreferencesCurrentHost);
    if (v && CFGetTypeID(v) == CFBooleanGetTypeID()) n = CFBooleanGetValue(v);
    else if (v && CFGetTypeID(v) == CFNumberGetTypeID()) CFNumberGetValue(v, kCFNumberIntType, &n);
    if (v) CFRelease(v);
    return n != 0;
}
static int cl_is_finder_key(CFStringRef k) { return k && CFGetTypeID(k) == CFStringGetTypeID() && CFEqual(k, CL_FINDER_KEY); }
static CFPropertyListRef cl_CFPreferencesCopyValue(CFStringRef k, CFStringRef a, CFStringRef u, CFStringRef h) { return cl_is_finder_key(k) ? NULL : CFPreferencesCopyValue(k, a, u, h); }
DYLD_INTERPOSE(cl_CFPreferencesCopyValue, CFPreferencesCopyValue)
static CFPropertyListRef cl_CFPreferencesCopyAppValue(CFStringRef k, CFStringRef a) { return cl_is_finder_key(k) ? NULL : CFPreferencesCopyAppValue(k, a); }
DYLD_INTERPOSE(cl_CFPreferencesCopyAppValue, CFPreferencesCopyAppValue)
static void cl_allow_finder(char *b, long n)
{
    static const char e[16] = "FNDRMACS\0\0\0\0\0\0\0"; long i;
    if (n < 200 || n > 0x100000 || !b) return;
    for (i = 0; i + 58 <= n; i++) if (b[i] == 'F' && !memcmp(b + i, e, 16) && !memcmp(b + i + 50, "cdevdlsu", 8)) {
        memcpy(b + i + 4, "\0\0\0\0", 4); fprintf(stderr, "[classicus] the Finder is allowed to run\n"); }
}
#include "fs_errlog.h"

/* ---- Folder Manager: Classic domain (kClassicDomain = -32762). 10.4 answered it from the Classic prefs;
   10.5 returns fnfErr, and TruBlueEnvironment's main thread then exits. ---- */
static const struct { OSType t; const char *sub; } classic_folders[] = {
    {'macs', ""}, {'extn', "Extensions"}, {'ctrl', "Control Panels"}, {'pref', "Preferences"}, {'font', "Fonts"},
    {'amnu', "Apple Menu Items"}, {'strt', "Startup Items"}, {'shdf', "Shutdown Items"}, {'appr', "Appearance"},
    {'asup', "Application Support"}, {'csnd', "Control Strip Modules"}, {'favs', "Favorites"}, {'help', "Help"},
    {'cmnu', "Contextual Menu Items"}, {0xC4736372 /* f-scr */, "Scripting Additions"}, {0x736372C4 /* scr-f */, "Scripts"},
    {0x616578C4 /* aex-f */, "../Applications (Mac OS 9)/Apple Extras"}, {'apps', "../Applications (Mac OS 9)"},
    {0x617374C4 /* ast-f */, "../Applications (Mac OS 9)/Assistants"}, {'ctrb', "Control Strip Modules"}, {'ilgf', "Internet Plug-Ins"},
    {'prof', "ColorSync Profiles"}, {'texx', "Text Encodings"}, {'ppdf', "Printer Descriptions"}, {'lang', "Language & Region Support"},
    {'flnt', "Launcher Items"}, {'macD', "Desktop Folder"}, {0, 0}};
static int classic_sysfolder_path(char *out, size_t n)
{
    CFDictionaryRef d = (CFDictionaryRef)CFPreferencesCopyValue(CFSTR("SystemFolder"), CFSTR("com.apple.Classic"), kCFPreferencesCurrentUser, kCFPreferencesCurrentHost);
    int ok = 0;
    if (d && CFGetTypeID(d) == CFDictionaryGetTypeID()) {
        CFStringRef p = (CFStringRef)CFDictionaryGetValue(d, CFSTR("FullPath"));
        if (p && CFGetTypeID(p) == CFStringGetTypeID()) ok = CFStringGetCString(p, out, n, kCFStringEncodingUTF8);
    }
    if (d) CFRelease(d);
    if (!ok) { strncpy(out, "/System Folder", n); out[n - 1] = 0; }
    return 1;
}
static OSErr classic_findfolder(OSType t, Boolean create, FSRef *ref)
{
    char path[1024]; int i; OSStatus e;
    classic_sysfolder_path(path, sizeof path);
    for (i = 0; classic_folders[i].t; i++) if (classic_folders[i].t == t) break;
    if (!classic_folders[i].t) { fprintf(stderr, "[classicus] FindFolder(kClassicDomain, '%.4s'): unknown type\n", (char *)&t); return fnfErr; }
    { const char *skip = cfg_get("CLASSICUS_FF_SKIP"); char hex[16]; snprintf(hex, sizeof hex, "%08lx", (unsigned long)t);
      if (skip && strstr(skip, hex)) { fprintf(stderr, "[classicus] FindFolder(kClassicDomain, '%.4s'): skipped by config\n", (char *)&t); return fnfErr; } }
    if (*classic_folders[i].sub) { strlcat(path, "/", sizeof path); strlcat(path, classic_folders[i].sub, sizeof path); }
    e = FSPathMakeRef((const UInt8 *)path, ref, NULL);
    if (e == fnfErr && create && mkdir(path, 0775) == 0) e = FSPathMakeRef((const UInt8 *)path, ref, NULL);
    fprintf(stderr, "[classicus] FindFolder(kClassicDomain, '%.4s') -> \"%s\" = %ld\n", (char *)&t, path, (long)e);
    return (OSErr)e;
}
static OSErr vf_FSFindFolder(short v, OSType t, Boolean c, FSRef *r)
{
    if (v == kClassicDomain) return classic_findfolder(t, c, r);
    bb_fix(&v, "FSFindFolder"); return FSFindFolder(v, t, c, r);
}
DYLD_INTERPOSE(vf_FSFindFolder, FSFindFolder)
static OSErr vf_FindFolder(short v, OSType t, Boolean c, short *fv, long *fd)
{
    if (v == kClassicDomain) {
        FSRef r; FSCatalogInfo ci; OSErr e = classic_findfolder(t, c, &r);
        if (!e) e = FSGetCatalogInfo(&r, kFSCatInfoVolume | kFSCatInfoNodeID, &ci, NULL, NULL, NULL);
        if (!e) { if (fv) *fv = ci.volume; if (fd) *fd = ci.nodeID; }
        return e;
    }
    bb_fix(&v, "FindFolder"); return FindFolder(v, t, c, fv, fd);
}
DYLD_INTERPOSE(vf_FindFolder, FindFolder)

/* Private CarbonCore: TBE tells the File Manager which host volume is the Blue Box (Classic) volume. */
extern void _FSSetBlueBoxVolume(long v);
static void my_FSSetBlueBoxVolume(long v)
{ fprintf(stderr, "[classicus] _FSSetBlueBoxVolume(%ld / 0x%lx)\n", v, v); bb_dev = v; bb_host = 0; _FSSetBlueBoxVolume(v); }
DYLD_INTERPOSE(my_FSSetBlueBoxVolume, _FSSetBlueBoxVolume)

/* ---- CPS call log (CLASSICUS_CPS_LOG=N: first N calls of each) ---- */
typedef long (*cps8)(long,long,long,long,long,long,long,long);
static int cps_lim = -1;
static int cps_on(int *n) { if (cps_lim < 0) { const char *v = cfg_get("CLASSICUS_CPS_LOG"); cps_lim = v ? atoi(v) : 0; } return ++*n <= cps_lim; }
extern long CPSDequeueServiceReq(long,long,long,long,long,long,long,long);
extern long CPSCompleteServiceReq(long,long,long,long,long,long,long,long);
extern long CPSLaunchApplication(long,long,long,long,long,long,long,long);
static int cl_is_105(void);
/* TBE calls this once, as it exits after Mac OS 9's Restart, to start Classic again. 10.5 follows garbage in the request and
   crashes. Leave a note instead: Classicus.app sees that TBE has gone and starts it. */
static long cl_CPSLaunchApplication(long a,long b,long c,long d,long e,long f,long g,long h)
{
    if (cl_is_105()) {
        char p[64]; int fd; snprintf(p, sizeof p, "/tmp/classicus-%d.restart", (int)getuid());
        cl_as_user(); unlink(p); fd = open(p, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600); if (fd >= 0) close(fd); cl_as_root();
        fprintf(stderr, "[classicus] Mac OS 9 was restarted: Classicus starts Classic again\n");
        return 0;
    }
    return CPSLaunchApplication(a,b,c,d,e,f,g,h);
}
DYLD_INTERPOSE(cl_CPSLaunchApplication, CPSLaunchApplication)
extern long CPSPBLaunchApplication(long,long,long,long,long,long,long,long);
/* Mac OS 9 offers everything it launches (Apple menu items...) to the host first. For a Mac OS 9 program 10.4 answers
   1027 and Mac OS 9 launches it itself; 10.5's LaunchServices says kLSNoClassicEnvironmentErr, which Mac OS 9 takes
   for a failure. */
static long cl_CPSPBLaunchApplication(long a,long b,long c,long d,long e,long f,long g,long h) { static int n; long r0 = CPSPBLaunchApplication(a,b,c,d,e,f,g,h), r = r0 == -10828 ? 1027 : r0; if (cps_on(&n) || r != r0) { fprintf(stderr, "[cps] <%s> CPSPBLaunchApplication(0x%lx, 0x%lx, 0x%lx, 0x%lx) = %ld", cl_curapp(), a,b,c,d, r); if (a > 0x1000 && a < 0xf0000000 && (a & 3) == 0) { unsigned long *p = (unsigned long *)a; fprintf(stderr, "  [*a: %lx %lx]", p[0], p[1]); } fputc(10, stderr); } return r; }
DYLD_INTERPOSE(cl_CPSPBLaunchApplication, CPSPBLaunchApplication)
extern long CPSMarkChildWindow(long,long,long,long,long,long,long,long);
/* 10.4 tied each window to its Classic child process (CPSMarkChildWindow) and removed a child's windows when it
   went away; 10.5 returns -600. Remember the owner ourselves (see CPSUnregisterChild). */
static struct { long wid; UInt32 low; } cl_wowner[512]; static int cl_nwowner;
static long cl_CPSMarkChildWindow(long a,long b,long c,long d,long e,long f,long g,long h)
{
    CL_PSN_IN(b) static int n; long r = CPSMarkChildWindow(a,b,c,d,e,f,g,h);
    UInt32 low = ((unsigned long)b > 0x1000 && (b & 3) == 0) ? ((UInt32 *)b)[1] : 0;
    if (cps_on(&n) || cfg_get("CLASSICUS_GFX_LOG")) fprintf(stderr, "[cps] CPSMarkChildWindow(0x%lx, %lx, %lx, %lx; psn %lx) = %ld <%s>\n", a, b, c, d, (unsigned long)low, r, cl_curapp());
    if (r == -600 && low && (low & 0xffff) == 1) {
        int i; for (i = 0; i < cl_nwowner && cl_wowner[i].wid != a; i++) ;
        if (i == cl_nwowner && cl_nwowner < 512) cl_nwowner++;
        if (i < 512) { cl_wowner[i].wid = a; cl_wowner[i].low = low; }
        return 0;
    }
    return r;
}
DYLD_INTERPOSE(cl_CPSMarkChildWindow, CPSMarkChildWindow)
extern long CPSOverrideKeyRegistration(long,long,long,long,long,long,long,long);
static long cl_CPSOverrideKeyRegistration(long a,long b,long c,long d,long e,long f,long g,long h) { static int n; long r = CPSOverrideKeyRegistration(a,b,c,d,e,f,g,h); if (cps_on(&n)) { fprintf(stderr, "[cps] CPSOverrideKeyRegistration(0x%lx, 0x%lx, 0x%lx, 0x%lx) = %ld", a,b,c,d, r); if (a > 0x1000 && a < 0xf0000000 && (a & 3) == 0) { unsigned long *p = (unsigned long *)a; fprintf(stderr, "  [*a: %lx %lx]", p[0], p[1]); } fputc(10, stderr); } return r; }
DYLD_INTERPOSE(cl_CPSOverrideKeyRegistration, CPSOverrideKeyRegistration)
extern long CPSUnoverrideKeyRegistration(long,long,long,long,long,long,long,long);
static long cl_CPSUnoverrideKeyRegistration(long a,long b,long c,long d,long e,long f,long g,long h) { static int n; long r = CPSUnoverrideKeyRegistration(a,b,c,d,e,f,g,h); if (cps_on(&n)) { fprintf(stderr, "[cps] CPSUnoverrideKeyRegistration(0x%lx, 0x%lx, 0x%lx, 0x%lx) = %ld", a,b,c,d, r); if (a > 0x1000 && a < 0xf0000000 && (a & 3) == 0) { unsigned long *p = (unsigned long *)a; fprintf(stderr, "  [*a: %lx %lx]", p[0], p[1]); } fputc(10, stderr); } return r; }
DYLD_INTERPOSE(cl_CPSUnoverrideKeyRegistration, CPSUnoverrideKeyRegistration)
extern long CPSGetNextProcess(long,long,long,long,long,long,long,long);
/* TBE itself isn't in the process list on 10.4; on 10.5 it is (type '????', no name): leave it out. */
static int cl_skip_self(const ProcessSerialNumber *p)
{
    static int on = -1; pid_t pid = 0;
    if (on < 0) { const char *v = cfg_get("CLASSICUS_LIST_TBE"); on = !(v && atoi(v)); }
    if (!on || GetProcessPID(p, &pid)) return 0;
    if (pid == getpid()) return 1;
    {   /* nor the Dock stand-ins of the Mac OS 9 applications: Mac OS 9's own menu lists the real ones already */
        static struct { pid_t pid; int proxy; } c[64]; static int n; int i;
        for (i = 0; i < 64; i++) if (c[i].pid == pid) return c[i].proxy;
        {   struct kinfo_proc k; size_t l = sizeof k; int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_PID, pid }, y;
            if (sysctl(mib, 4, &k, &l, 0, 0) || l < sizeof k) return 0;
            y = !strncmp(k.kp_proc.p_comm, "ClassicDockProxy", MAXCOMLEN);
            i = n++ & 63; c[i].proxy = y; c[i].pid = pid; return y; }
    }
}
static long cl_CPSGetNextProcess(long a,long b,long c,long d,long e,long f,long g,long h) { static int n; long r;if (a) ((ProcessSerialNumber *)a)->lowLongOfPSN = cl_m2h(((ProcessSerialNumber *)a)->lowLongOfPSN); r = CPSGetNextProcess(a,b,c,d,e,f,g,h); while (r == 0 && a && cl_skip_self((ProcessSerialNumber *)a)) r = CPSGetNextProcess(a,b,c,d,e,f,g,h); if (r == 0) cl_psn_out(a); if (cps_on(&n)) { fprintf(stderr, "[cps] CPSGetNextProcess(0x%lx, 0x%lx, 0x%lx, 0x%lx) = %ld", a,b,c,d, r); if (a > 0x1000 && a < 0xf0000000 && (a & 3) == 0) { unsigned long *p = (unsigned long *)a; fprintf(stderr, "  [*a: %lx %lx]", p[0], p[1]); } fputc(10, stderr); } return r; }
DYLD_INTERPOSE(cl_CPSGetNextProcess, CPSGetNextProcess)

/* ---- Classicus launch requests: 10.5's window server never queues Classic service requests, so we do.
   Request layout (as dequeued on 10.4): +0 type (0 = launch), +4 id, +8/+c requester PSN, +10 flags (0x00070000),
   +18 data (vm_allocate'd, TBE vm_deallocates it) = POSIX path of the app, +1c data size, +20/+24 PSN. ---- */
#include <sys/types.h>
#include <fcntl.h>
#include <IOKit/IOKitLib.h>
#include <sys/sysctl.h>
#include <sys/mman.h>
extern void sys_icache_invalidate(void *, size_t);
#include <dirent.h>
struct cl_req { UInt32 type, low; char path[1024]; };   /* type 0: launch path; 2/3: hide/show the child low */
static struct cl_req cl_q[32]; static int cl_qh, cl_qt; static pthread_mutex_t cl_qm = PTHREAD_MUTEX_INITIALIZER;
static UInt32 cl_keep_low; static time_t cl_keep_until; static volatile int cl_keep_step;   /* Hide Others: the application that stays */
static void cl_tell_proxy(UInt32 low, int hidden)
{
    char b[16]; CFStringRef o; snprintf(b, sizeof b, "%lx", (unsigned long)low); o = CFStringCreateWithCString(0, b, kCFStringEncodingASCII);
    CFNotificationCenterPostNotification(CFNotificationCenterGetDistributedCenter(), hidden ? CFSTR("net.classicus.hidden") : CFSTR("net.classicus.shown"), o, 0, true); CFRelease(o);
}
static struct { UInt32 id, low; int hide; } cl_hs_req[32];   /* hide/show requests Mac OS 9 is working on */
static void cl_set_hidden(UInt32 low, int on);
static UInt32 cl_next_id = 0x43530001; /* 'CS' 0001 */
static int cl_dequeue(struct cl_req *out)
{
    int ok = 0; pthread_mutex_lock(&cl_qm);
    if (cl_qh != cl_qt) { *out = cl_q[cl_qh]; cl_qh = (cl_qh + 1) % 32; ok = 1; }
    pthread_mutex_unlock(&cl_qm); return ok;
}
static void cl_enqueue_req(UInt32 type, UInt32 low, const char *path)
{
    pthread_mutex_lock(&cl_qm);
    if ((cl_qt + 1) % 32 != cl_qh) { cl_q[cl_qt].type = type; cl_q[cl_qt].low = low; strlcpy(cl_q[cl_qt].path, path, sizeof cl_q[cl_qt].path); cl_qt = (cl_qt + 1) % 32; }
    pthread_mutex_unlock(&cl_qm);
}
static void cl_enqueue(const char *path) { cl_enqueue_req(0, 0, path); }
extern long CPSDequeueServiceReq(long,long,long,long,long,long,long,long);
extern long CPSCompleteServiceReq(long,long,long,long,long,long,long,long);
static long cl_CPSDequeueServiceReq(long a,long b,long c,long d,long e,long f,long g,long h)
{
    struct cl_req rq;
    if (a && cl_dequeue(&rq)) {
        UInt32 *r = (UInt32 *)a; vm_address_t buf = 0; size_t len = strlen(rq.path);
        if (rq.type) {   /* +8/+c: the process to terminate, hide or show */
            memset(r, 0, 0x28); r[0] = rq.type; r[1] = cl_next_id++; r[3] = rq.low;
            if (rq.type != 1) cl_hs_req[r[1] % 32].id = r[1]; cl_hs_req[r[1] % 32].low = rq.low; cl_hs_req[r[1] % 32].hide = rq.type == 2;
            fprintf(stderr, "[classicus] service request %08lx: %s child %lx\n", (unsigned long)r[1], rq.type == 1 ? "terminate" : rq.type == 2 ? "hide" : "show", (unsigned long)rq.low);
            return 0;
        }
        if (vm_allocate(mach_task_self(), &buf, len, TRUE) == KERN_SUCCESS) {
            memcpy((void *)buf, rq.path, len);
            memset(r, 0, 0x28);
            r[0] = 0; r[1] = cl_next_id++; r[4] = 0x00070000; r[6] = (UInt32)buf; r[7] = len;
            fprintf(stderr, "[classicus] service request %08lx: launch \"%s\"\n", (unsigned long)r[1], rq.path);
            return 0;
        }
    }
    { long res = CPSDequeueServiceReq(a,b,c,d,e,f,g,h);
      if (res == 0 && a) dump_mem("CPSDequeueServiceReq buffer (native)", a, 64);
      return res; }
}
DYLD_INTERPOSE(cl_CPSDequeueServiceReq, CPSDequeueServiceReq)
/* Mac OS 9 asks the host to open items it can't open itself - Apple menu items, Control Panels and other Finder
   jobs that Classic Support hands to Mac OS X - with LSOpenCFURLRef. On 10.5 LaunchServices refuses anything that
   needs Classic (kLSNoClassicEnvironmentErr, -10828), so take those back into Classic ourselves. */
static long cl_LSOpenCFURLRef(CFURLRef u, CFURLRef *out)
{
    long r = LSOpenCFURLRef(u, out); char p[1024] = "";
    if (u) CFURLGetFileSystemRepresentation(u, true, (UInt8 *)p, sizeof p);
    fprintf(stderr, "[classicus] LSOpenCFURLRef(\"%s\") = %ld\n", p, r);
    if (r == -10828 && p[0]) {
        /* not here: this runs on Mac OS 9's own thread, which has to keep running to launch the item. Hand the
           path to the FIFO thread, as Classicus would. */
        char fifo[64], line[1100]; int fd, n;
        snprintf(fifo, sizeof fifo, "/tmp/classicus-%d.fifo", (int)getuid());
        n = snprintf(line, sizeof line, "%s\n", p);
        if ((fd = open(fifo, O_WRONLY | O_NONBLOCK)) >= 0) { r = write(fd, line, n) == n ? 0 : -10828; close(fd); }
        fprintf(stderr, "[classicus]   opened in Classic: %ld\n", r);
    }
    return r;
}
DYLD_INTERPOSE(cl_LSOpenCFURLRef, LSOpenCFURLRef)
static long cl_CPSCompleteServiceReq(long a,long b,long c,long d,long e,long f,long g,long h)
{
    if ((a & 0xffff0000) == 0x43530000) { fprintf(stderr, "[classicus] service request %08lx completed: %ld\n", a, b);
        if (cl_hs_req[a % 32].id == (UInt32)a) { cl_hs_req[a % 32].id = 0; if (!b) cl_set_hidden(cl_hs_req[a % 32].low, cl_hs_req[a % 32].hide); }   /* the window server does this on 10.4 */
        return 0; }
    return CPSCompleteServiceReq(a,b,c,d,e,f,g,h);
}
DYLD_INTERPOSE(cl_CPSCompleteServiceReq, CPSCompleteServiceReq)

/* Per-user control files: <dir>/classicus-<uid>.fifo takes paths to open in Classic, one per line;
   <dir>/classicus-<uid>.ready exists while Mac OS 9 is up (written when the Finder stand-in registers). */
static const char *cl_fifo_path(void) { static char p[128]; if (!p[0]) snprintf(p, sizeof p, "/tmp/classicus-%d.fifo", (int)getuid()); return p; }
static void cl_quit_child(UInt32 low);
static const char *cl_ready_path(void) { static char p[128]; if (!p[0]) snprintf(p, sizeof p, "/tmp/classicus-%d.ready", (int)getuid()); return p; }
static void cl_ready_cleanup(void) { char p[128]; snprintf(p, sizeof p, "/tmp/classicus-%d.apps", (int)getuid()); cl_as_user(); unlink(cl_ready_path()); unlink(cl_fifo_path()); unlink(p); cl_as_root(); }
static void cl_mark_ready(UInt32 fndr)
{   /* line 1: TBE's pid; line 2: the Finder stand-in's (Classic Support's) fake PSN, for Classic.prefPane/.menu */
    int fd; cl_as_user(); fd = open(cl_ready_path(), O_WRONLY | O_CREAT | O_TRUNC, 0644); cl_as_root();
    if (fd >= 0) { char b[64]; int n = snprintf(b, sizeof b, "%d\n%lx\n", (int)getpid(), (unsigned long)fndr); write(fd, b, n); fchown(fd, getuid(), getgid()); close(fd); }
    atexit(cl_ready_cleanup);
}
typedef long (*bal_do_service_fn)(void);
#define TBE_DoServiceRequests ((bal_do_service_fn)0x5e04e228)
static struct cl_child *cl_kid_by_type(OSType type);
static OSStatus cl_open_document(const char *path);
static OSStatus cl_open_with(const char *app, const char *doc);
static void cl_ae_relay(const char *req, const char *rep, UInt32 low);
static int cl_kids_used(int i);
static struct cl_child *cl_kid_at(int i);
static void cl_front_request(unsigned long low);
static void cl_synth(UInt32 type, UInt16 sub, UInt32 low);
static void cl_poke(void);
static int cl_child_hidden(UInt32 low), cl_is_child(UInt32 low);
struct cl_child;
static OSStatus cl_send_simple_ae(struct cl_child *k, AEEventClass cls, AEEventID id);
static struct cl_child *cl_kid_by_type(OSType type);
static void *cl_fb_base_ext(void);
static void cl_finder_start(void); static void cl_finder_window(int if_none);
/* is this call made for the real Mac OS 9 Finder? (While Mac OS 9 starts, its Process Manager runs under the name "Finder" too.) */
static int cl_in_finder(void);
static void cl_quit_kid(int i);
static UInt32 cl_kid_low(int i);
static int cl_finder_ran;   /* the real Finder has run since Classic started */
static OSType cl_kid_type(int i);
/* applications (and Classic desk accessories / appe) are launched by service request, everything else via odoc */
static int cl_is_application(const char *path)
{
    FSRef ref; FSCatalogInfo ci; FileInfo *fi = (FileInfo *)ci.finderInfo;
    if (FSPathMakeRef((const UInt8 *)path, &ref, NULL)) return 1;
    if (FSGetCatalogInfo(&ref, kFSCatInfoFinderInfo | kFSCatInfoNodeFlags, &ci, NULL, NULL, NULL)) return 1;
    if (ci.nodeFlags & kFSNodeIsDirectoryMask) return 0;
    return fi->fileType == 'APPL' || fi->fileType == 'appe' || fi->fileType == 'APPC' || fi->fileType == 'APPD' || fi->fileType == 'dfil' || fi->fileType == 'cdev' || fi->fileType == 'FNDR';
}
static void *cl_launch_thread(void *arg)
{
    const char *fifo = cl_fifo_path();
    cl_as_user(); unlink(fifo); mkfifo(fifo, 0600); cl_as_root();
    fprintf(stderr, "[classicus] launch requests: %s\n", fifo);
    for (;;) {
        char line[1100]; FILE *f; cl_as_user(); f = fopen(fifo, "r"); cl_as_root();
        if (!f) { sleep(1); continue; }
        while (fgets(line, sizeof line, f)) {
            size_t n = strlen(line); while (n && (line[n-1] == '\n' || line[n-1] == '\r')) line[--n] = 0;
            if (!n) continue;
            if (line[0] == '!') {   /* commands */
                /* the others read and write this (root) process's memory: only if root said so in shim.conf */
                if (strcmp(line, "!quitapps") && strncmp(line, "!quit ", 6) && strncmp(line, "!kill ", 6) && strncmp(line, "!front ", 7) && strncmp(line, "!hide ", 6) && strncmp(line, "!show ", 6) && strncmp(line, "!openwith ", 10)
                    && strncmp(line, "!aerelay ", 9) && strcmp(line, "!finder on") && strcmp(line, "!finder off") && strcmp(line, "!finderwin") && strcmp(line, "!finderdock")) { const char *dbg = cfg_get("CLASSICUS_DEBUG_COMMANDS"); if (!dbg || dbg[0] != '1') { fprintf(stderr, "[classicus] \"%.20s\": debugging commands are off\n", line); continue; } }
                int x, y, w, hh; unsigned int col;
                if (!strcmp(line, "!quitapps")) {   /* ask every Mac OS 9 application to quit (they may ask to save) */
                    int i; for (i = 0; i < 256; i++) if (cl_kids_used(i) && cl_kid_type(i) != 'FNDR') cl_quit_kid(i);     /* not the Finder: it has nothing to save, and ending it by force can stop all of Mac OS 9 */
                    continue;
                }
                if (!strcmp(line, "!finder on")) { cl_finder_start(); TBE_DoServiceRequests(); continue; }   /* the pane's checkbox */
                if (!strcmp(line, "!finder off")) { int i; for (i = 0; i < 256; i++) if (cl_kids_used(i) && cl_kid_type(i) == 'FNDR') cl_quit_kid(i); continue; }
                if (!strcmp(line, "!finderwin")) { cl_finder_window(0); continue; }    /* "Open Mac OS 9 Finder Window" */
                if (!strcmp(line, "!finderdock")) { cl_finder_window(1); continue; }   /* its Dock icon was clicked */
                if (!strncmp(line, "!kill ", 6)) {   /* Force Quit of its Dock icon: as on 10.4, Mac OS 9 ends the application */
                    UInt32 low = strtoul(line + 6, 0, 16);
                    if (cl_is_child(low)) { cl_enqueue_req(1, low, ""); cl_synth(0x15, 0x10, low); cl_poke(); }   /* handled in TBE's own event loop, not on this thread */
                    continue;
                }
                if (!strncmp(line, "!quit ", 6)) {   /* ask one Mac OS 9 application to quit (Dock icon's Quit) */
                    { UInt32 q = (UInt32)strtoul(line + 6, 0, 16); int i, f = 0; for (i = 0; i < 256; i++) if (cl_kids_used(i) && cl_kid_type(i) == 'FNDR' && cl_kid_low(i) == q) { cl_quit_kid(i); f = 1; } if (!f) cl_quit_child(q); }
                    continue;
                }
                if (!strncmp(line, "!find ", 6)) { /* look for a string in Mac OS 9's memory */
                    static char ck[65536 + 64]; unsigned long ad2; vm_size_t g2; int hits = 0; size_t L2 = strlen(line + 6);
                    for (ad2 = 0; ad2 < 0x20000000 && hits < 12; ad2 += 65536) { unsigned long q2; g2 = 0;
                        if (vm_read_overwrite(mach_task_self(), ad2, 65536, (vm_address_t)ck, &g2) != KERN_SUCCESS) continue;
                        for (q2 = 0; q2 + L2 <= g2 && hits < 12; q2++) if (ck[q2] == line[6] && !memcmp(ck + q2, line + 6, L2)) { hits++; dump_mem("find", (ad2 + q2) & ~15UL, 160); } }
                    fprintf(stderr, "[find] %d hits for \"%s\"\n", hits, line + 6); continue; }
                if (!strncmp(line, "!poke ", 6)) { /* "!poke addr word": change a word of Mac OS 9 code (debugging) */
                    char *e3; unsigned long a3 = strtoul(line + 6, &e3, 16), w3 = strtoul(e3, 0, 16); kern_return_t kr = vm_protect(mach_task_self(), a3 & ~4095UL, 4096, 0, VM_PROT_READ | VM_PROT_WRITE | VM_PROT_EXECUTE | VM_PROT_COPY); if (!kr) *(volatile unsigned long *)a3 = w3;
                    sys_icache_invalidate((void *)a3, 4); fprintf(stderr, "[poke] %08lx = %08lx (%d)\n", a3, w3, kr); continue; }
                if (!strncmp(line, "!findw ", 7)) { /* "!findw w w ...": look for words in Mac OS 9's memory */
                    static char ck[65536]; unsigned long pw[8], ad2, q2; int np = 0, hits = 0; char *e3 = line + 7; vm_size_t g2;
                    while (np < 8 && *e3) { char *b3 = e3; pw[np] = strtoul(b3, &e3, 16); if (e3 == b3) break; np++; }
                    for (ad2 = 0; np && ad2 < 0x90000000 && hits < 12; ad2 += 65536) { g2 = 0;
                        if (vm_read_overwrite(mach_task_self(), ad2, 65536, (vm_address_t)ck, &g2) != KERN_SUCCESS) continue;
                        for (q2 = 0; q2 + 4 * np <= g2; q2 += 4) if (!memcmp(ck + q2, pw, 4 * np)) { hits++; fprintf(stderr, "[findw] %08lx\n", ad2 + q2); } }
                    fprintf(stderr, "[findw] %d hits\n", hits); continue; }
                if (!strncmp(line, "!probe ", 7)) { /* "!probe zone addr": count passes through a Mac OS 9 PowerPC instruction (not a branch) and keep r3-r6 and
                       the caller's r31, by a detour through memory allocated from zone up, which must be within 32 MB of addr (0x41002000). "!probes" lists them. */
                    char *e3; unsigned long z = strtoul(line + 7, &e3, 16), a3 = strtoul(e3, 0, 16), *t, d3; int i3 = cl_nprobe;
                    if (i3 >= 16) continue;
                    if (!i3) { vm_address_t za = z; for (; za < z + 0x800000 && vm_allocate(mach_task_self(), &za, 8192, 0); za += 0x10000) ; cl_pzone = za; fprintf(stderr, "[probe] zone %08lx\n", (unsigned long)za); } z = cl_pzone + 128 * i3; t = (unsigned long *)z; d3 = z + 96;
                    vm_protect(mach_task_self(), z & ~4095UL, 8192, 0, VM_PROT_READ | VM_PROT_WRITE | VM_PROT_EXECUTE | VM_PROT_COPY);
                    vm_protect(mach_task_self(), a3 & ~4095UL, 4096, 0, VM_PROT_READ | VM_PROT_WRITE | VM_PROT_EXECUTE | VM_PROT_COPY);
                    { int q3, bad = 0; for (q3 = 0; q3 < 32; q3++) if (t[q3]) bad = 1; if (bad) { fprintf(stderr, "[probe] zone %08lx is in use\n", z); continue; } }
                    t[0] = 0x3d800000 | (((d3 + 0x8000) >> 16) & 0xffff);              /* lis r12,hi(d3) */
                    t[1] = 0x398c0000 | (d3 & 0xffff);                                 /* addi r12,r12,lo(d3) */
                    t[2] = 0x906c0004; t[3] = 0x908c0008; t[4] = 0x90ac000c; t[5] = 0x90cc0010; t[6] = 0x93ec0014;   /* stw r3-r6,r31 */
                    t[7] = 0x816c0000; t[8] = 0x396b0001; t[9] = 0x916c0000;           /* count (r11) */
                    t[10] = 0x904c0018;                                                /* stw r2 */
                    t[11] = *(unsigned long *)a3; t[12] = 0x48000000 | ((a3 + 4 - (z + 48)) & 0x3fffffc);
                    sys_icache_invalidate(t, 52); cl_paddr[i3] = a3; cl_nprobe++;
                    *(volatile unsigned long *)a3 = 0x48000000 | ((z - a3) & 0x3fffffc); sys_icache_invalidate((void *)a3, 4);
                    fprintf(stderr, "[probe] #%d at %08lx (was %08lx)\n", i3, a3, t[11]); continue; }
                if (!strcmp(line, "!probes")) { int i3; for (i3 = 0; i3 < cl_nprobe; i3++) { unsigned long *d3 = (unsigned long *)(cl_pzone + 128 * i3 + 96);
                    fprintf(stderr, "[probe] #%d %08lx: %lu passes, r3 %08lx r4 %08lx r5 %08lx r6 %08lx r31 %08lx r2 %08lx\n", i3, cl_paddr[i3], d3[0], d3[1], d3[2], d3[3], d3[4], d3[5], d3[6]); } continue; }
                if (!strncmp(line, "!stack", 6)) { int st_n = atoi(line + 6), st_i; for (st_i = 0; st_i < (st_n > 0 ? st_n : 1); st_i++) { cl_os9_stack("now"); usleep(1700); } continue; }
                if (!strncmp(line, "!watch ", 7)) { pthread_t wt; pthread_create(&wt, 0, cl_watch_thread, (void *)atol(line + 7)); continue; }
                if (!strncmp(line, "!peek ", 6)) { unsigned long ad = strtoul(line + 6, 0, 16); int ln = 64; char *sp2 = strchr(line + 6, ' '); if (sp2) ln = atoi(sp2 + 1); dump_mem("peek", ad, ln);
                    if (cfg_get("CLASSICUS_PEEK_CF")) { CFStringRef ds = CFCopyDescription((CFTypeRef)ad); char b3[512] = ""; if (ds) { CFStringGetCString(ds, b3, sizeof b3, kCFStringEncodingUTF8); CFRelease(ds); } fprintf(stderr, "[peek] CF: %s\n", b3); }
                    continue; }
                if (!strcmp(line, "!voltab")) { /* TBE's host<->Mac OS 9 volume table (TBE @0x5e087f5c: blocks of 7 x 0x94-byte entries, +4 host vRefNum, +8 Mac OS 9 vRefNum) */
                    unsigned long *blk = *(unsigned long **)0x5e087f5c; int b2 = 0, i2;
                    while (blk && b2++ < 8) { for (i2 = 0; i2 < 7; i2++) { char *en = (char *)blk + 4 + i2 * 0x94; fprintf(stderr, "[voltab] blk %p #%d host %d os9 %d  words %08lx %08lx %08lx %08lx\n", blk, i2, *(short *)(en + 4), *(short *)(en + 8), ((unsigned long *)en)[0], ((unsigned long *)en)[1], ((unsigned long *)en)[2], ((unsigned long *)en)[3]); } blk = (unsigned long *)blk[0]; }
                    continue; }
                if (!strncmp(line, "!balwin ", 8)) { bal_window = atoi(line + 8); fprintf(stderr, "[classicus] logging the next %d BAL calls (needs CLASSICUS_BAL_LOG)\n", bal_window); continue; }
                if (!strncmp(line, "!fslog ", 7)) { int nn = atoi(line + 7); if (nn < 0) fsd_trace_all = -nn; else fsd_err_budget = nn; fprintf(stderr, "[classicus] logging the next %d failing / %d File Manager calls\n", fsd_err_budget, fsd_trace_all); continue; }
                if (!strncmp(line, "!aerelay ", 9)) {   /* "!aerelay <request file>\t<reply file>[\t<psn>]" */
                    char *tab = strchr(line + 9, '\t'), *tab2;   /* optional third field: the target's PSN (else Classic Support) */
                    if (tab) { *tab = 0; tab2 = strchr(tab + 1, '\t'); if (tab2) *tab2 = 0;
                               cl_ae_relay(line + 9, tab + 1, tab2 ? (UInt32)strtoul(tab2 + 1, 0, 16) : 0); }
                    continue;
                }
                if (!strncmp(line, "!openwith ", 10)) {   /* "!openwith <app path>\t<document path>" */
                    char *tab = strchr(line + 10, '\t');
                    if (tab) { *tab = 0; cl_open_with(line + 10, tab + 1); }
                    continue;
                }
                if (!strncmp(line, "!hide ", 6) || !strncmp(line, "!show ", 6)) {   /* hide or show one Mac OS 9 application */
                    UInt32 low = strtoul(line + 6, 0, 16); int hide = line[1] == 'h';
                    if (hide && low == cl_keep_low && time(0) < cl_keep_until) { cl_tell_proxy(low, 0); continue; }
                    if (cl_is_child(low) && cl_child_hidden(low) != hide) { cl_enqueue_req(hide ? 2 : 3, low, ""); TBE_DoServiceRequests(); }
                    continue;
                }
                if (!strncmp(line, "!front ", 7)) {   /* bring a Mac OS 9 application to the front */
                    unsigned long low = strtoul(line + 7, 0, 16);
                    if (time(0) < cl_keep_until && low != cl_keep_low) low = cl_keep_low;   /* hiding the others makes the host activate a stand-in */
                    cl_front_request(low);
                    continue;
                }
                if (!strcmp(line, "!shutdown") || !strcmp(line, "!restart")) {
                    /* ask Mac OS 9 to shut down the way the Finder's Special menu does: 'aevt'/'shut' (or 'rest') to
                       the Finder stand-in; Mac OS 9 quits its applications (they may ask to save) and then TBE exits */
                    cl_send_simple_ae(cl_kid_by_type('FNDR'), kCoreEventClass, line[1] == 's' ? 'shut' : 'rest');
                    continue;
                }
                if (sscanf(line, "!protect %d", &y) == 1 && cl_fb_base_ext()) {   /* debug: write-protect one page of a shadow row */
                    unsigned long pg = ((unsigned long)cl_fb_base_ext() + (unsigned long)y * 10240 + 1600) & ~4095UL;
                    fprintf(stderr, "[classicus] protect page %lx: %d\n", pg, mprotect((void *)pg, 4096, PROT_READ));
                    continue;
                }
                { unsigned long va, len; int pr;   /* debug: change the protection of any range */
                  if (sscanf(line, "!vprot %lx %lx %d", &va, &len, &pr) == 3) {
                      fprintf(stderr, "[classicus] vprot %lx+%lx -> %d: %d\n", va, len, pr, vm_protect(mach_task_self(), va, len, 0, pr));
                      continue; } }
                if (sscanf(line, "!unprotect %d", &y) == 1 && cl_fb_base_ext()) {
                    unsigned long pg = ((unsigned long)cl_fb_base_ext() + (unsigned long)y * 10240 + 1600) & ~4095UL;
                    fprintf(stderr, "[classicus] unprotect page %lx: %d\n", pg, mprotect((void *)pg, 4096, PROT_READ | PROT_WRITE));
                    continue;
                }
                if (sscanf(line, "!fill %d %d %d %d %x", &x, &y, &w, &hh, &col) == 5 && cl_fb_base_ext()) {
                    int i, j; for (j = y; j < y + hh; j++) for (i = x; i < x + w; i++) ((UInt32 *)((char *)cl_fb_base_ext() + j * 10240))[i] = col;
                    fprintf(stderr, "[classicus] filled %d,%d %dx%d with %06x in the shadow\n", x, y, w, hh, col);
                }
                continue;
            }
            fprintf(stderr, "[classicus] launch request \"%s\"\n", line);
            if (!cl_is_application(line) && cl_open_document(line) != fnfErr) continue;
            cl_enqueue(line);
            TBE_DoServiceRequests();
        }
        fclose(f);
    }
    return 0;
}
static int cl_in_finder(void)
{ int i; if (strcmp(cl_curapp(), "Finder")) return 0; for (i = 0; i < 256; i++) if (cl_kids_used(i) && cl_kid_type(i) == 'FNDR') return 1; return 0; }
/* ask an application to quit. The Finder would quit all the others and Classic too, so it is ended like by Force Quit (it has nothing to save) */
static void cl_quit_kid(int i)
{
    if (cl_kid_type(i) != 'FNDR') { cl_send_simple_ae(cl_kid_at(i), kCoreEventClass, kAEQuitApplication); return; }
    cl_enqueue_req(1, cl_kid_low(i), ""); cl_synth(0x15, 0x10, cl_kid_low(i)); cl_poke();
}
/* start the System Folder's Finder beside Classic Support (unless it runs) */
static void cl_finder_start(void)
{
    char p[1024]; int i;
    for (i = 0; i < 256; i++) if (cl_kids_used(i) && cl_kid_type(i) == 'FNDR') return;
    classic_sysfolder_path(p, sizeof p - 8); strcat(p, "/Finder");
    if (access(p, F_OK)) { fprintf(stderr, "[classicus] no Finder at %s\n", p); return; }
    fprintf(stderr, "[classicus] starting the Mac OS 9 Finder\n"); cl_enqueue(p);
}
static void classicus_start_launcher(void)
{
    pthread_t th; const char *v = cfg_get("CLASSICUS_LAUNCH_FIFO");
    if (v && atoi(v) == 0) return;
    pthread_create(&th, 0, cl_launch_thread, 0);
}


/* ---- Fake Classic child processes (10.5 has no CPS child processes). Each Mac OS 9 process registered through
   CPSRegisterChild gets a Tiger-style PSN {0, slot<<16 | 1} with an EVEN slot >= 0x40: TBE's ID table (0x80 headers x 0x200 slots) reserves even slots (state 0xff) for CPS PSNs and uses odd ones for its own MP objects; 10.4's WindowServer only hands out even PSN indexes; CPS calls on such PSNs are emulated here. ---- */
/* Mac OS 9 processes that are applications to Mac OS X (Dock tile, menus): as on 10.4 that includes desk accessories,
   Apple menu applications and control panels, not background processes ('appe', the Finder stand-in 'FNDR') */
static int cl_app_type(OSType t) { return t == 'APPL' || t == 'APPD' || t == 'APPC' || t == 'dfil' || t == 'cdev' || t == 'FNDR'; }
struct cl_child { UInt32 low; OSType type, creator; char name[64]; char path[256]; int used; mach_port_t aeport; };
static struct cl_child cl_kids[256]; static pthread_mutex_t cl_km = PTHREAD_MUTEX_INITIALIZER;
static UInt32 cl_front_low;                                  /* last Classic child brought to front */
static UInt32 cl_last_app_low;                               /* last Classic application registered */
static ProcessSerialNumber cl_self;                           /* TBE's own PSN */
static struct cl_child *cl_kid(UInt32 low);
static int cl_is_fake(const ProcessSerialNumber *p)
{
    return p && (unsigned long)p > 0x1000 && cl_kid(p->lowLongOfPSN) != 0 && p->highLongOfPSN == 0 && (p->lowLongOfPSN & 0xffff) == 1 && (p->lowLongOfPSN >> 16) >= 0x40 && (p->lowLongOfPSN >> 16) <= 0x1fe && !((p->lowLongOfPSN >> 16) & 1);
}
static struct cl_child *cl_kid(UInt32 low) { struct cl_child *k = &cl_kids[((low >> 16) >> 1) & 0xff]; return (k->used && k->low == low) ? k : 0; }
static struct cl_child *cl_kid_by_type(OSType type) { int i; for (i = 0; i < 256; i++) if (cl_kids[i].used && cl_kids[i].type == type && !(type == 'FNDR' && cl_kids[i].creator != 'bbox')) return &cl_kids[i]; return 0; }
/* Find the Mac OS 9 application for a creator code: the desktop database first, then a scan of the usual folders. */
static int cl_find_app_scan(const char *dir, OSType creator, char *out, size_t outlen, int depth)
{
    DIR *d; struct dirent *e; int found = 0;
    if (depth < 0 || !(d = opendir(dir))) return 0;
    while (!found && (e = readdir(d))) {
        char p[1024]; FSRef ref; FSCatalogInfo ci; FileInfo *fi = (FileInfo *)ci.finderInfo;
        if (e->d_name[0] == '.') continue;
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        if (FSPathMakeRef((const UInt8 *)p, &ref, NULL) || FSGetCatalogInfo(&ref, kFSCatInfoFinderInfo | kFSCatInfoNodeFlags, &ci, NULL, NULL, NULL)) continue;
        if (ci.nodeFlags & kFSNodeIsDirectoryMask) { if (!strstr(e->d_name, ".app")) found = cl_find_app_scan(p, creator, out, outlen, depth - 1); }
        else if ((fi->fileType == 'APPL' || fi->fileType == 'APPC' || fi->fileType == 'APPD') && fi->fileCreator == creator) { strlcpy(out, p, outlen); found = 1; }
    }
    closedir(d);
    return found;
}
static int cl_find_app(OSType creator, char *out, size_t outlen)
{
    /* the disk with the System Folder first, then the startup disk */
    char sys[1024], a9[1100], *q; const char *dirs[5]; int i, n = 0;
    classic_sysfolder_path(sys, sizeof sys);
    strlcpy(a9, sys, sizeof a9); if ((q = strrchr(a9, '/'))) *q = 0;
    strlcat(a9, "/Applications (Mac OS 9)", sizeof a9);
    dirs[n++] = a9; if (strcmp(a9, "/Applications (Mac OS 9)")) dirs[n++] = "/Applications (Mac OS 9)";
    dirs[n++] = sys; dirs[n++] = "/Applications"; dirs[n] = 0;
    for (i = 0; dirs[i]; i++) if (cl_find_app_scan(dirs[i], creator, out, outlen, dirs[i + 1] ? 3 : 1)) return 1;
    return 0;
}
static struct cl_child *cl_kid_by_creator(OSType creator) { int i; for (i = 0; i < 256; i++) if (cl_kids[i].used && cl_kids[i].creator == creator && cl_app_type(cl_kids[i].type)) return &cl_kids[i]; return 0; }
/* Send 'aevt'/'odoc' with an alias of path to a Classic process, through the Apple Event port TBE listens on for it. */
/* Mac OS 9 answers our own events although they ask for no reply. The answers go to TBE's Apple Event port, which nobody
   reads: after about six the port is full, and the next answer stops all of Mac OS 9 (its only thread sits in
   AESendMessage) for more than a minute. Remember the return IDs of what we send and drop the answers. */
static SInt32 cl_noans[64]; static int cl_noans_n;
static void cl_expect_no_answer(const AppleEvent *ae)
{ SInt32 id = 0; DescType t; Size z; if (!AEGetAttributePtr(ae, keyReturnIDAttr, typeSInt32, &t, &id, sizeof id, &z)) cl_noans[cl_noans_n++ & 63] = id; }
static int cl_unwanted_answer(const AppleEvent *ae)
{
    AEEventClass c = 0; AEEventID e = 0; SInt32 id = 0; DescType t; Size z; int i;
    if (AEGetAttributePtr(ae, keyEventClassAttr, typeType, &t, &c, sizeof c, &z) || AEGetAttributePtr(ae, keyEventIDAttr, typeType, &t, &e, sizeof e, &z)) return 0;
    if (c != kCoreEventClass || e != kAEAnswer || AEGetAttributePtr(ae, keyReturnIDAttr, typeSInt32, &t, &id, sizeof id, &z)) return 0;
    for (i = 0; i < 64 && i < cl_noans_n; i++) if ((SInt16)cl_noans[i] == (SInt16)id) return 1;
    return 0;
}
static OSStatus cl_send_simple_ae(struct cl_child *k, AEEventClass cls, AEEventID id)
{
    AEDesc target = {typeNull, 0}; AppleEvent ae = {typeNull, 0}; OSStatus err; mach_port_t port;
    if (!k || !(port = k->aeport)) return procNotFound;
    err = AECreateDesc(typeMachPort, &port, sizeof port, &target);
    if (!err) err = AECreateAppleEvent(cls, id, &target, kAutoGenerateReturnID, kAnyTransactionID, &ae);
    if (!err) cl_expect_no_answer(&ae);
    if (!err) err = AESendMessage(&ae, NULL, kAENoReply | kAECanInteract | kAECanSwitchLayer, kAEDefaultTimeout);
    fprintf(stderr, "[classicus] '%.4s'/'%.4s' -> %s (port 0x%x): %ld\n", (char *)&cls, (char *)&id, k->name, port, (long)err);
    AEDisposeDesc(&ae); AEDisposeDesc(&target);
    return err;
}
static OSStatus cl_send_odoc(struct cl_child *k, const char *path)
{
    FSRef ref; AliasHandle al = 0; AEDesc target = {typeNull, 0}, list = {typeNull, 0}; AppleEvent ae = {typeNull, 0};
    OSStatus err; mach_port_t port = k->aeport;
    if (!port) return procNotFound;
    if ((err = FSPathMakeRef((const UInt8 *)path, &ref, NULL))) return err;
    if ((err = FSNewAlias(NULL, &ref, &al))) return err;
    err = AECreateDesc(typeMachPort, &port, sizeof port, &target);
    if (!err) err = AECreateAppleEvent(kCoreEventClass, kAEOpenDocuments, &target, kAutoGenerateReturnID, kAnyTransactionID, &ae);
    if (!err) err = AECreateList(NULL, 0, false, &list);
    if (!err) { HLock((Handle)al); err = AEPutPtr(&list, 1, typeAlias, *al, GetHandleSize((Handle)al)); HUnlock((Handle)al); }
    if (!err) err = AEPutParamDesc(&ae, keyDirectObject, &list);
    if (!err) cl_expect_no_answer(&ae);
    if (!err) err = AESendMessage(&ae, NULL, kAENoReply | kAECanInteract | kAECanSwitchLayer, kAEDefaultTimeout);
    fprintf(stderr, "[classicus] odoc \"%s\" -> %s (port 0x%x): %ld\n", path, k->name, port, (long)err);
    AEDisposeDesc(&ae); AEDisposeDesc(&list); AEDisposeDesc(&target); DisposeHandle((Handle)al);
    return err;
}
static void cl_enqueue(const char *path);
typedef long (*bal_do_service_fn2)(void);
/* Open a document: launch its creator application in Classic if needed, then send it 'odoc'. */
static OSStatus cl_open_document(const char *path)
{
    FSRef ref; FSCatalogInfo ci; FileInfo *fi = (FileInfo *)ci.finderInfo; char app[1024]; struct cl_child *k; int i;
    if (FSPathMakeRef((const UInt8 *)path, &ref, NULL) || FSGetCatalogInfo(&ref, kFSCatInfoFinderInfo, &ci, NULL, NULL, NULL)) return fnfErr;
    if (!(k = cl_kid_by_creator(fi->fileCreator))) {
        if (!cl_find_app(fi->fileCreator, app, sizeof app)) { fprintf(stderr, "[classicus] no Mac OS 9 application for creator '%.4s' of \"%s\"\n", (char *)&fi->fileCreator, path); return afpItemNotFound; }
        fprintf(stderr, "[classicus] opening \"%s\" with \"%s\"\n", path, app);
        cl_enqueue(app); ((bal_do_service_fn2)0x5e04e228)();
        for (i = 0; i < 300 && !((k = cl_kid_by_creator(fi->fileCreator)) && k->aeport); i++) usleep(100000);
        if (!k || !k->aeport) return procNotFound;
        sleep(2);   /* let it finish starting up (it gets 'oapp' first) */
    }
    return cl_send_odoc(k, path);
}
/* Relay an Apple Event to the Finder stand-in (Classic Support) and wait for its reply. Used by the UI shim for the
   Classic pane's Memory/Versions tab ('bevt'/'rpri', 'bevt'/'rver'): req and rep are files holding flattened
   descriptors (AEFlattenDesc), the request event and the reply. */
static void cl_ae_relay(const char *req, const char *rep, UInt32 low)
{
    struct cl_child *k = low ? cl_kid(low) : cl_kid_by_type('FNDR'); AEDesc in = {typeNull, 0}, target = {typeNull, 0}; AppleEvent ae = {typeNull, 0}, reply = {typeNull, 0};
    OSStatus err = procNotFound; OSType cls = 0, eid = 0; DescType t; Size sz; long i, n = 0; char *buf = 0, tmp[1100]; FILE *f; long len = 0;
    mach_port_t port = k ? k->aeport : 0;
    cl_as_user(); f = fopen(req, "rb"); cl_as_root();
    if (f) { fseek(f, 0, SEEK_END); len = ftell(f); rewind(f); buf = malloc(len > 0 ? len : 1); if (buf && fread(buf, 1, len, f) != (size_t)len) len = 0; fclose(f); }
    if (port && buf && len > 0 && !(err = AEUnflattenDesc(buf, &in))) {
        AEGetAttributePtr(&in, keyEventClassAttr, typeType, &t, &cls, sizeof cls, &sz);
        AEGetAttributePtr(&in, keyEventIDAttr, typeType, &t, &eid, sizeof eid, &sz);
        err = AECreateDesc(typeMachPort, &port, sizeof port, &target);
        if (!err) err = AECreateAppleEvent(cls, eid, &target, kAutoGenerateReturnID, kAnyTransactionID, &ae);
        if (!err && !AECountItems(&in, &n)) for (i = 1; i <= n; i++) { AEKeyword kw; AEDesc d; if (!AEGetNthDesc(&in, i, typeWildCard, &kw, &d)) { AEPutParamDesc(&ae, kw, &d); AEDisposeDesc(&d); } }
        if (!err) err = AESendMessage(&ae, &reply, kAEWaitReply, 300);   /* 5 s */
    }
    fprintf(stderr, "[classicus] AE relay '%.4s'/'%.4s' -> %s: %ld\n", (char *)&cls, (char *)&eid, k ? k->name : "?", (long)err);
    snprintf(tmp, sizeof tmp, "%s.tmp", rep);
    cl_as_user();
    if ((f = fopen(tmp, "wb"))) {
        if (!err) { Size fl = AESizeOfFlattenedDesc(&reply); char *ob = malloc(fl); if (ob && !AEFlattenDesc(&reply, ob, fl, &fl)) fwrite(ob, 1, fl, f); free(ob); }
        fclose(f); rename(tmp, rep);
    }
    cl_as_root();
    free(buf); AEDisposeDesc(&in); AEDisposeDesc(&target); AEDisposeDesc(&ae); AEDisposeDesc(&reply);
}
/* "Open With": open a document with a given Mac OS 9 application (launched first if it isn't running). */
static OSStatus cl_open_with(const char *app, const char *doc)
{
    FSRef ref; FSCatalogInfo ci; FileInfo *fi = (FileInfo *)ci.finderInfo; struct cl_child *k = 0; OSType cr; int i;
    if (FSPathMakeRef((const UInt8 *)app, &ref, NULL) || FSGetCatalogInfo(&ref, kFSCatInfoFinderInfo, &ci, NULL, NULL, NULL)) return fnfErr;
    cr = fi->fileCreator;
    for (i = 0; i < 256 && !k; i++) if (cl_kids[i].used && cl_app_type(cl_kids[i].type) && !strcmp(cl_kids[i].path, app)) k = &cl_kids[i];
    if (!k) k = cl_kid_by_creator(cr);
    if (!k) {
        fprintf(stderr, "[classicus] opening \"%s\" with \"%s\" (Open With)\n", doc, app);
        cl_enqueue(app); ((bal_do_service_fn2)0x5e04e228)();
        for (i = 0; i < 300 && !((k = cl_kid_by_creator(cr)) && k->aeport); i++) usleep(100000);
        if (!k || !k->aeport) return procNotFound;
        sleep(2);
    }
    return cl_send_odoc(k, doc);
}
/* /tmp/classicus-<uid>.apps: the running Mac OS 9 applications, one "psnlow<TAB>creator<TAB>name<TAB>path" per line,
   for Classicus.app (Classic applications have no Dock icons on 10.5) */
static void cl_write_apps_file(void)
{
    char p[128], tmp[140]; FILE *f; int i;
    snprintf(p, sizeof p, "/tmp/classicus-%d.apps", (int)getuid()); snprintf(tmp, sizeof tmp, "%s.new", p);
    cl_as_user();
    if (!(f = fopen(tmp, "w"))) { cl_as_root(); return; }
    for (i = 0; i < 256; i++) if (cl_kids[i].used && cl_app_type(cl_kids[i].type) && cl_kids[i].creator != 'bbox')
        fprintf(f, "%lx\t%.4s\t%s\t%s\n", (unsigned long)cl_kids[i].low, (char *)&cl_kids[i].creator, cl_kids[i].name, cl_kids[i].path);
    fclose(f); rename(tmp, p); cl_as_root();
}
static void cl_self_psn(void) { if (!cl_self.lowLongOfPSN) GetCurrentProcess(&cl_self); }
extern long CPSPBGetProcessInfo(long,long,long,long,long,long,long,long);
/* Mac OS 9 path of a Classic child as 10.4 reports it ("/System Folder/Classic Support",
   "/System Folder/Apple Menu Items/Calculator"). */
static void cl_child_path(struct cl_child *k, char *path, size_t n)
{
    if ((k->type == 'FNDR' && k->creator == 'bbox')) { static char sys[1024]; if (!sys[0]) classic_sysfolder_path(sys, sizeof sys); snprintf(path, n, "%s/Classic Support", sys); }
    else if (k->path[0] == '/') snprintf(path, n, "%s", k->path); else snprintf(path, n, "/%s", k->name);
}
/* CPSPBGetProcessInfo(PSN *, info block, flags, ...): Mac OS 9's Process Manager asks the host about a process -
   e.g. when the Apple menu opens a desk accessory. Our child PSNs are fake (10.5 has no CPS children): answer for
   them with TBE's own process, patched with the child's type, creator and PSN. */
static long cl_CPSPBGetProcessInfo(long a,long b,long c,long d,long e,long f,long g,long h)
{
    ProcessSerialNumber p = {0, 0}; long r; static int n; struct cl_child *k = 0;
    if (a) memcpy(&p, (void *)a, sizeof p);
    if (cl_is_fake(&p)) k = cl_kid(p.lowLongOfPSN);
    if (k) { ProcessSerialNumber self; cl_self_psn(); self = cl_self; r = CPSPBGetProcessInfo((long)&self,b,c,d,e,f,g,h);
        /* make it look like 10.4's answer for a Classic child (seen on Tiger): +8 parent PSN low (1 for the Finder
           stand-in, else the Finder stand-in), +c TBE's pid, +14 0 (a Classic process; TBE's own answer has 2 here,
           so Mac OS 9 sent Apple Events for its own processes out to Mac OS X), +18 flags, +1c type, +20 creator. */
        if (!r && b) { UInt32 *w = (UInt32 *)b; struct cl_child *fk = cl_kid_by_type('FNDR');
            w[2] = (k->type == 'FNDR' && k->creator == 'bbox') ? 1 : (fk ? fk->low : 1); w[3] = getpid(); w[5] = 0; w[6] = (k->type == 'FNDR' && k->creator == 'bbox') ? 0x400 : 0;
            w[7] = k->type; w[8] = k->creator; w[9] = 0xffffffff;
            if (cfg_get("CLASSICUS_PI_W4")) w[4] = strtoul(cfg_get("CLASSICUS_PI_W4"), 0, 16);
            /* +0x40 buffer length, +0x44 buffer, +0x48 length needed: the process's path, which TBE turns into
               the FSSpec Mac OS 9 gets for the process (LaunchApplication's caller). TBE's own path made Mac OS 9
               give up on Apple menu items; 10.4 gives the Mac OS 9 path of the Classic process. */
            { char path[300]; size_t L; cl_child_path(k, path, sizeof path); L = strlen(path) + 1; w[18] = L;
              if (w[17] && w[16] >= L) memcpy((void *)w[17], path, L); } } }
    else if (cl_in_finder()) {   /* it quits every process it knows when it quits, restarts or shuts down: show it none of Mac OS X's */
        static int nf; if (nf++ < 6) fprintf(stderr, "[classicus] CPSPBGetProcessInfo(%lx) for the Finder: no such process\n", a ? (unsigned long)((ProcessSerialNumber *)a)->lowLongOfPSN : 0);
        r = procNotFound; }
    else { CL_PSN_IN(a) r = CPSPBGetProcessInfo(a,b,c,d,e,f,g,h); if (!r && b) ((UInt32 *)b)[2] = cl_h2m(((UInt32 *)b)[2]); }
    if (cps_on(&n) || r) {
        fprintf(stderr, "[cps] <%s> CPSPBGetProcessInfo(psn %lx.%lx%s, %lx, %lx, %lx) = %ld\n", cl_curapp(), (unsigned long)p.highLongOfPSN, (unsigned long)p.lowLongOfPSN, k ? " fake" : "", b, c, d, r);
        if (b) dump_mem("CPSPBGetProcessInfo block", b, 0x60);
    }
    return r;
}
DYLD_INTERPOSE(cl_CPSPBGetProcessInfo, CPSPBGetProcessInfo)
extern long CPSProcessInformationCopyDictionary(long,long,long,long,long,long,long,long);
/* Same for the dictionary form (Mac OS 9 asks for it right after CPSPBGetProcessInfo when it opens an Apple menu
   item): 10.4 returns a dictionary for a Classic child, 10.5 NULL for our fake PSNs - answer with TBE's. */
static void cl_dset_str(CFMutableDictionaryRef d, const char *k, const char *v)
{ CFStringRef ks = CFStringCreateWithCString(0, k, kCFStringEncodingUTF8), vs = CFStringCreateWithCString(0, v, kCFStringEncodingMacRoman);
  if (ks && vs) CFDictionarySetValue(d, ks, vs); if (ks) CFRelease(ks); if (vs) CFRelease(vs); }
static void cl_dset_num(CFMutableDictionaryRef d, const char *k, CFNumberType t, const void *v)
{ CFStringRef ks = CFStringCreateWithCString(0, k, kCFStringEncodingUTF8); CFNumberRef n = CFNumberCreate(0, t, v);
  if (ks && n) CFDictionarySetValue(d, ks, n); if (ks) CFRelease(ks); if (n) CFRelease(n); }
static void cl_dset_bool(CFMutableDictionaryRef d, const char *k, int v)
{ CFStringRef ks = CFStringCreateWithCString(0, k, kCFStringEncodingUTF8); if (ks) { CFDictionarySetValue(d, ks, v ? kCFBooleanTrue : kCFBooleanFalse); CFRelease(ks); } }
static void cl_ostype_str(OSType t, char *o) { o[0] = t >> 24; o[1] = t >> 16; o[2] = t >> 8; o[3] = t; o[4] = 0; }
/* Build the dictionary 10.4 gives for a Classic child (seen on Tiger: FileType/FileCreator, the Mac OS 9 path as
   CFBundleExecutable/BundlePath, Flavor 0, Attributes 0x400 for Classic Support, PSN). 10.5 knows nothing of our
   fake PSNs; given TBE's own dictionary (Flavor 2, type '????') Mac OS 9 doesn't go on to launch the Apple menu item. */
static CFDictionaryRef cl_child_dict(struct cl_child *k)
{
    CFMutableDictionaryRef d = CFDictionaryCreateMutable(0, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    char t[5], c[5], path[300]; SInt32 zero = 0, attr = (k->type == 'FNDR' && k->creator == 'bbox') ? 0x400 : 0, sess = 256; SInt64 psn = k->low; int fndr = (k->type == 'FNDR' && k->creator == 'bbox');
    cl_ostype_str(k->type, t); cl_ostype_str(k->creator, c);
    cl_child_path(k, path, sizeof path);
    cl_dset_bool(d, "IsHiddenAttr", 0); cl_dset_num(d, "SessionID", kCFNumberSInt32Type, &sess);
    cl_dset_bool(d, "LSBackgroundOnly", fndr); cl_dset_str(d, "FileCreator", c);
    cl_dset_num(d, "LSUIPresentationMode", kCFNumberSInt32Type, &zero); cl_dset_num(d, "Attributes", kCFNumberSInt32Type, &attr);
    cl_dset_bool(d, "RequiresCarbon", 0); cl_dset_str(d, "CFBundleExecutable", path);
    cl_dset_num(d, "PSN", kCFNumberSInt64Type, &psn); cl_dset_bool(d, "IsCheckedInAttr", 1);
    cl_dset_bool(d, "RequiresClassic", 0); cl_dset_bool(d, "LSSystemWillDisplayDeathNotification", 0);
    cl_dset_str(d, "FileType", t); cl_dset_bool(d, "LSUIElement", 0);
    cl_dset_str(d, "CFBundleName", fndr ? "Classic Support" : k->name); cl_dset_str(d, "BundlePath", path);
    cl_dset_num(d, "Flavor", kCFNumberSInt32Type, &zero);
    if (!fndr) { struct cl_child *fk = cl_kid_by_type('FNDR'); SInt64 par = fk ? fk->low : 1; cl_dset_num(d, "ParentPSN", kCFNumberSInt64Type, &par); }
    { CFDictionaryRef r = CFDictionaryCreateCopy(0, d); CFRelease(d); return r; }
}
static long cl_CPSProcessInformationCopyDictionary(long a,long b,long c,long d,long e,long f,long g,long h)
{
    ProcessSerialNumber p = {0, 0}; long r; static int n; struct cl_child *k = 0;
    if (a) memcpy(&p, (void *)a, sizeof p);
    if (cl_is_fake(&p)) k = cl_kid(p.lowLongOfPSN);
    if ((k || cfg_get("CLASSICUS_CPS_DICT_ANY")) && cfg_get("CLASSICUS_CPS_DICT_BALWIN")) bal_window = atoi(cfg_get("CLASSICUS_CPS_DICT_BALWIN"));
    if ((k || cfg_get("CLASSICUS_CPS_DICT_ANY")) && cfg_get("CLASSICUS_CPS_DICT_FSLOG")) fsd_trace_all = atoi(cfg_get("CLASSICUS_CPS_DICT_FSLOG"));
    if (k && !cfg_get("CLASSICUS_CPS_TBE_DICT")) r = (long)cl_child_dict(k);
    else if (k) { ProcessSerialNumber self; cl_self_psn(); self = cl_self; r = CPSProcessInformationCopyDictionary((long)&self,b,c,d,e,f,g,h); }
    else { CL_PSN_IN(a) r = CPSProcessInformationCopyDictionary(a,b,c,d,e,f,g,h);
        if (r) { CFMutableDictionaryRef m = CFDictionaryCreateMutableCopy(0, 0, (CFDictionaryRef)r); static const char *ks[] = { "PSN", "ParentPSN" }; int i;
            for (i = 0; m && i < 2; i++) { CFStringRef kn = CFStringCreateWithCString(0, ks[i], kCFStringEncodingUTF8); CFNumberRef v = CFDictionaryGetValue(m, kn); SInt64 x;
                if (v && CFGetTypeID(v) == CFNumberGetTypeID() && CFNumberGetValue(v, kCFNumberSInt64Type, &x) && !(x >> 32)) { x = cl_h2m((UInt32)x); cl_dset_num(m, ks[i], kCFNumberSInt64Type, &x); }
                CFRelease(kn); }
            if (m) { CFRelease((CFTypeRef)r); r = (long)m; } } }
    if (cps_on(&n) || !r) { fprintf(stderr, "[cps] CPSProcessInformationCopyDictionary(psn %lx.%lx%s, %lx) = %lx\n", (unsigned long)p.highLongOfPSN, (unsigned long)p.lowLongOfPSN, k ? " fake" : "", b, r);
        if (r && cfg_get("CLASSICUS_CPS_DICT_LOG")) { CFStringRef ds = CFCopyDescription((CFTypeRef)r); static char buf[32768]; buf[0] = 0; if (ds) { CFStringGetCString(ds, buf, sizeof buf, kCFStringEncodingUTF8); CFRelease(ds); } fprintf(stderr, "    %s\n", buf); } }
    return r;
}
DYLD_INTERPOSE(cl_CPSProcessInformationCopyDictionary, CPSProcessInformationCopyDictionary)
static void cl_quit_child(UInt32 low) { struct cl_child *k = cl_kid(low); if (k && cl_app_type(k->type)) cl_send_simple_ae(k, kCoreEventClass, kAEQuitApplication); }
static UInt32 cl_add_kid(OSType type, OSType creator, const char *path, UInt32 plen)
{
    static UInt32 next = 0x40; UInt32 low; /* even slots only: TBE reserves even ID slots (state 0xff) for PSNs */ struct cl_child *k; const char *b; int i;
    pthread_mutex_lock(&cl_km);
    for (i = 0; i < 96; i++) { low = (next << 16) | 1; next += 2; if (next > 0xfe) next = 0x40; if (!cl_kids[((low >> 16) >> 1) & 0xff].used) break; }
    k = &cl_kids[((low >> 16) >> 1) & 0xff]; memset(k, 0, sizeof *k);
    k->used = 1; k->low = low; k->type = type; k->creator = creator;
    if (type == 'FNDR' && creator != 'bbox') cl_finder_ran = 1;
    if (path) { if (plen >= sizeof k->path) plen = sizeof k->path - 1; memcpy(k->path, path, plen); k->path[plen] = 0; }
    b = strrchr(k->path, '/'); strlcpy(k->name, b ? b + 1 : k->path, sizeof k->name);
    if (cl_app_type(type) && creator != 'bbox') cl_last_app_low = low;
    pthread_mutex_unlock(&cl_km);
    cl_write_apps_file();
    return low;
}
/* ---- Synthesized window-server process notifications. 10.4's WindowServer tells TBE about front-process
   changes with event records (type 0x14 = Classic activated [psn = previous front], 0x13 = deactivated
   [psn = Classic front child], 0x15 sub 2 = front process is now psn). 10.5 sends none, so a watcher thread
   detects front changes and queues records; TBE's event loop (0x5e050be8) calls CGSGetNextEventRecordFromMessage
   until it fails, so queued records are handed out after the real ones; a dummy message with id 'CLAS' sent to
   TBE's window-server event port wakes the loop. ---- */
#define CL_POKE_ID 0x434c4153
#define CL_SQ_MASK 127
static unsigned char cl_sq[CL_SQ_MASK + 1][0xac]; static int cl_sq_h, cl_sq_t; static pthread_mutex_t cl_sqm = PTHREAD_MUTEX_INITIALIZER;
static volatile int cl_poke_pending;
static mach_port_t cl_evt_port; static unsigned char cl_last_rec[0xac]; static int cl_have_last;
static int cl_front_on_tbe = -1; static ProcessSerialNumber cl_last_host;
static int cl_synth_on(void) { static int v = -1; if (v < 0) { const char *s = cfg_get("CLASSICUS_SYNTH"); v = s ? atoi(s) : 1; } return v; }
static void cl_synth(UInt32 type, UInt16 sub, UInt32 psnlow)
{
    unsigned char *r;
    psnlow = cl_h2m(psnlow);
    if (!cl_synth_on()) return;
    pthread_mutex_lock(&cl_sqm);
    if (((cl_sq_t + 1) & CL_SQ_MASK) != cl_sq_h) {
        r = cl_sq[cl_sq_t]; memset(r, 0, 0xac);
        *(UInt32 *)(r + 0) = 0x00020000; *(UInt32 *)(r + 4) = 0xac; *(UInt32 *)(r + 8) = type;
        if (cl_have_last) { memcpy(r + 0x18, cl_last_rec + 0x18, 8); memcpy(r + 0x58, cl_last_rec + 0x58, 4); memcpy(r + 0x60, cl_last_rec + 0x60, 8); }
        if (type == 0x13 || type == 0x14) { *(UInt32 *)(r + 0x24) = 0x40; *(UInt16 *)(r + 0x6e) = 0x40; }
        else { *(UInt16 *)(r + 0x6c) = sub; *(UInt16 *)(r + 0x6e) = sub; }
        *(UInt32 *)(r + 0x74) = psnlow;
        cl_sq_t = (cl_sq_t + 1) & CL_SQ_MASK;
        fprintf(stderr, "[synth] queued type 0x%lx sub 0x%x psn %lx\n", (unsigned long)type, sub, (unsigned long)psnlow);
    }
    pthread_mutex_unlock(&cl_sqm);
}
static int cl_synth_pop(void *dst)
{
    int ok = 0; pthread_mutex_lock(&cl_sqm);
    if (cl_sq_h != cl_sq_t) { memcpy(dst, cl_sq[cl_sq_h], 0xac); cl_sq_h = (cl_sq_h + 1) & CL_SQ_MASK; ok = 1; }
    pthread_mutex_unlock(&cl_sqm); return ok;
}
static void cl_poke(void)
{
    mach_msg_header_t m; kern_return_t kr;
    if (!cl_evt_port) { fprintf(stderr, "[synth] no event port yet\n"); return; }
    if (cl_poke_pending) return;
    cl_poke_pending = 1;
    memset(&m, 0, sizeof m);
    m.msgh_bits = MACH_MSGH_BITS(MACH_MSG_TYPE_MAKE_SEND, 0); m.msgh_size = sizeof m;
    m.msgh_remote_port = cl_evt_port; m.msgh_id = CL_POKE_ID;
    kr = mach_msg(&m, MACH_SEND_MSG | MACH_SEND_TIMEOUT, sizeof m, 0, MACH_PORT_NULL, 50, MACH_PORT_NULL);
    if (kr) { cl_poke_pending = 0; fprintf(stderr, "[synth] poke failed %x\n", kr); }
}
/* The shim's own Carbon calls (LaunchServices check-in, TransformProcessType) give TBE a default window-server
   connection, and 10.5 routes the process's keyboard (and some mouse) events there instead of TBE's own
   connection. Drain the default connection and hand its events to TBE. */
extern long CGSGetNextEventRecord(long cid, void *rec, long len);
extern long _CGSDefaultConnection(void);
static long cl_tbe_cid;
static void cl_forward_default_events(void)
{
    static int on = -1; long cid; unsigned char buf[0xac]; int i;
    if (on < 0) { const char *v = cfg_get("CLASSICUS_EVT_FORWARD"); on = v ? atoi(v) : 1; }
    if (!on || !cl_tbe_cid) return;
    cid = _CGSDefaultConnection();
    if (!cid || cid == cl_tbe_cid) return;
    for (i = 0; i < 16; i++) {
        memset(buf, 0, sizeof buf);
        if (CGSGetNextEventRecord(cid, buf, sizeof buf) != 0) break;
        if (*(UInt32 *)(buf + 8) == 0) break;
        { static int n; if (cfg_get("CLASSICUS_EVT_LOG") && n++ < atoi(cfg_get("CLASSICUS_EVT_LOG"))) fprintf(stderr, "[fwd] type 0x%lx from conn %lx\n", (unsigned long)*(UInt32 *)(buf + 8), cid); }
        pthread_mutex_lock(&cl_sqm);
        if (((cl_sq_t + 1) & CL_SQ_MASK) != cl_sq_h) { memcpy(cl_sq[cl_sq_t], buf, 0xac); cl_sq_t = (cl_sq_t + 1) & CL_SQ_MASK; }
        pthread_mutex_unlock(&cl_sqm);
    }
}
/* 10.5's window server only signals TBE's event port now and then; poll the event stream. */
static void *cl_poll_thread(void *arg)
{
    const char *v = cfg_get("CLASSICUS_EVT_POLL"); int ms = v ? atoi(v) : 10;
    if (ms <= 0) return 0;
    while (!cl_evt_port) usleep(200000);
    for (;;) {
        usleep(ms * 1000);
        cl_poke();
    }
    return 0;
}
static struct cl_child *cl_kid(UInt32 low);
static UInt32 cl_kid_low(int i);
static UInt32 cl_front_kid(void)
{
    if (cl_front_low && cl_kid(cl_front_low) && !cl_child_hidden(cl_front_low)) return cl_front_low;
    if (cl_last_app_low && cl_kid(cl_last_app_low) && !cl_child_hidden(cl_last_app_low)) return cl_last_app_low;
    { int i; for (i = 255; i >= 0; i--) if (cl_kids_used(i) && !cl_child_hidden(cl_kid_low(i))) return cl_kid_low(i); }
    return 0;
}
static int cl_tbe_is_front(void)
{
    ProcessSerialNumber f; cl_self_psn();
    return GetFrontProcess(&f) == 0 && f.highLongOfPSN == cl_self.highLongOfPSN && f.lowLongOfPSN == cl_self.lowLongOfPSN;
}
/* When Classic becomes the active application, bring all of TBE's windows (kept in their relative order) above
   other applications' windows, as 10.4's window server did when a Classic process came to the front. */
extern long CGSOrderWindow(long,long,long,long,long,long,long,long);
extern long CGSGetOnScreenWindowList(long cid, long target, long count, long *list, long *outCount);
extern long CGSWindowIsOrderedIn(long, long, unsigned char *);
extern long CGSGetWindowBounds(long cid, long wid, CGRect *r);
static int cl_is_105(void);
static void cl_raise_windows(void)
{
    long wids[64], n = 0, i; static int on = -1;
    if (on < 0) { const char *v = cfg_get("CLASSICUS_RAISE"); on = v ? atoi(v) : 1; }
    if (!on || !cl_tbe_cid) return;
    if (CGSGetOnScreenWindowList(cl_tbe_cid, cl_tbe_cid, 64, wids, &n) != 0) return;
    for (i = n - 1; i >= 0; i--) CGSOrderWindow(cl_tbe_cid, wids[i], 1 /* above */, 0, 0, 0, 0, 0);
}
static pthread_mutex_t cl_fm = PTHREAD_MUTEX_INITIALIZER;
static void cl_front_check(void)
{
    ProcessSerialNumber f; int on;
    pthread_mutex_lock(&cl_fm); cl_self_psn();
    if (GetFrontProcess(&f) == 0) {
        on = f.highLongOfPSN == cl_self.highLongOfPSN && f.lowLongOfPSN == cl_self.lowLongOfPSN;
        if (on != cl_front_on_tbe) {
            UInt32 kid = cl_front_kid();
            if (on) { cl_raise_windows(); cl_synth(0x14, 0, cl_last_host.lowLongOfPSN); if (kid) cl_synth(0x15, 2, kid); }
            else if (cl_front_on_tbe == 1) { if (kid) cl_synth(0x13, 0, kid); cl_synth(0x15, 2, f.lowLongOfPSN); }
            if (on || cl_front_on_tbe == 1) cl_poke();
            cl_front_on_tbe = on;
        } else if (!on && f.lowLongOfPSN != cl_last_host.lowLongOfPSN) { cl_synth(0x15, 2, f.lowLongOfPSN); cl_poke(); }
        if (!on) cl_last_host = f;
    }
    pthread_mutex_unlock(&cl_fm);
}
/* Mac OS X applications that start (4) or quit (8): Mac OS 9 keeps its own list of processes, to find the ones it sends
   Apple Events to */
static void cl_process_check(void)
{
    static UInt32 known[256], now[256]; static int nk = -1; int n = 0, i, j; ProcessSerialNumber p = {0, kNoProcess};
    while (n < 256 && GetNextProcess(&p) == noErr) if (!cl_skip_self(&p)) now[n++] = p.lowLongOfPSN;
    if (nk >= 0) {
        int any = 0;
        for (i = 0; i < n; i++) { for (j = 0; j < nk && known[j] != now[i]; j++) ; if (j == nk) { cl_synth(0x15, 4, now[i]); any = 1; } }
        for (i = 0; i < nk; i++) { for (j = 0; j < n && now[j] != known[i]; j++) ; if (j == n) { cl_synth(0x15, 8, known[i]); any = 1; } }
        if (any) cl_poke();
    }
    memcpy(known, now, sizeof now); nk = n;
}
/* after Hide Others: hiding the front Mac OS X application brings the next one forward, still visible, and Mac OS 9 then
   loses track of who is in front. Go over them again and put the application that stays back in front. */
static void cl_host_show_all(int show);
static void cl_keep_front(void)
{
    int k = --cl_keep_step;
    if (k == 9 || k == 5) cl_host_show_all(0);
    if ((k == 7 || k == 3) && !cl_tbe_is_front()) { ProcessSerialNumber s; cl_self_psn(); s = cl_self; SetFrontProcess(&s); }
    if (k == 0 && cl_kid(cl_keep_low)) { cl_raise_windows(); cl_synth(0x15, 2, cl_keep_low); cl_poke(); }
}
static long cl_mbar_wid;
extern long CGSNewRegionWithRect(const CGRect *r, long *out);
extern long CGSReleaseRegion(long region);
extern long CGSSetWindowLevel(long,long,long,long,long,long,long,long);
extern long CGSSetWindowTags(long,long,long,long,long,long,long,long);
static int cl_own_flush(long cid, CGRect dirty);
/* Full-screen programs hide Mac OS 9's menu bar. 10.4's Classic then told SystemUIServer and the Dock to go away with a
   notification 10.5 doesn't know, and the menu bar on screen is another application's (Classic has none of its own). Put a
   window over it; like all of Classic's windows it shows the piece of the shadow framebuffer behind it. */
static long cl_cover_window(int w, int h)
{
    static long wid; static int cw; CGRect r = CGRectMake(0, 0, w, h); long reg = 0; int nw = 0; UInt32 tags[2] = { 0x8, 0 };
    static OSStatus (*neww)(long, int, float, float, long, int *); static int (*mask)(long, long, int);
    if (wid && cw == w) return wid;
    if (!neww) { neww = dlsym(RTLD_DEFAULT, "CGSNewWindow"); mask = dlsym(RTLD_DEFAULT, "CGSSetWindowEventMask"); }
    if (wid) { CGSOrderWindow(cl_tbe_cid, wid, 0, 0, 0, 0, 0, 0); wid = 0; }
    if (!neww || CGSNewRegionWithRect(&r, &reg) || !reg) return 0;
    if (neww(cl_tbe_cid, 2, 0, 0, reg, &nw) == 0 && nw) {
        wid = nw; cw = w; CGSSetWindowTags(cl_tbe_cid, wid, (long)tags, 32, 0, 0, 0, 0); CGSSetWindowLevel(cl_tbe_cid, wid, 26, 0, 0, 0, 0, 0);
        if (mask) mask(cl_tbe_cid, wid, 0x5e);     /* mouse buttons and moves */
    }
    CGSReleaseRegion(reg); return wid;
}
static void cl_kiosk_check(void)
{
    static int on; static long cover; int want = 0; unsigned char oi = 1; CGRect cr; long wids[64], n = 0, i;
    if (!cl_is_105() || !cl_tbe_cid) return;
    if (cl_mbar_wid && cl_front_on_tbe == 1 && cl_front_kid() && CGSWindowIsOrderedIn(cl_tbe_cid, cl_mbar_wid, &oi) == 0) {
        CGRect r, m; CGDirectDisplayID d = CGMainDisplayID(); size_t w = CGDisplayPixelsWide(d), h = CGDisplayPixelsHigh(d);
        if (oi && CGSGetWindowBounds(cl_tbe_cid, cl_mbar_wid, &m) == 0 && CGRectIsEmpty(m)) oi = 0;      /* TBE empties its shape instead */
        if (!oi && CGSGetOnScreenWindowList(cl_tbe_cid, cl_tbe_cid, 64, wids, &n) == 0)
            for (i = 0; i < n && !want; i++) if (wids[i] != cl_mbar_wid && CGSGetWindowBounds(cl_tbe_cid, wids[i], &r) == 0 &&
                r.origin.x <= 0 && r.origin.y <= 0 && r.origin.x + r.size.width >= w && r.origin.y + r.size.height >= h) want = 1;
    }
    if (want != on) {
        on = want;
        if (want && (cover = cl_cover_window(CGDisplayPixelsWide(CGMainDisplayID()), 22))) {
            CGSOrderWindow(cl_tbe_cid, cover, 1, 0, 0, 0, 0, 0); if (CGSGetWindowBounds(cl_tbe_cid, cover, &cr) == 0) cl_own_flush(cl_tbe_cid, cr); }
        else if (!want && cover) { CGSOrderWindow(cl_tbe_cid, cover, 0, 0, 0, 0, 0, 0); cover = 0; }
        fprintf(stderr, "[classicus] full-screen Mac OS 9 program: %s (cover window %lx)\n", want ? "menu bar covered" : "gone", cover);
    }
}
static void *cl_front_thread(void *arg) { while (!cl_evt_port) usleep(200000); for (;;) { static int n; usleep(150000); cl_front_check(); cl_kiosk_check(); if (cl_keep_step) cl_keep_front(); if (++n % 6 == 0) cl_process_check(); } return 0; }
extern long CGSWindowIsOrderedIn(long, long, unsigned char *);
static int cl_is_105(void);
/* Spaces: an application that comes forward and has windows, but none in the space on screen, takes the user to them (the
   Dock does that for the host's applications, unless the user turned it off) */
static void cl_space_follow(UInt32 low)
{
    static OSStatus (*cur)(long, int *), (*set)(long, int), (*win)(long, long, int *); static int init; int now = 0, to = 0, i; Boolean ok = false;
    if (!init) { cur = dlsym(RTLD_DEFAULT, "CGSGetWorkspace"); set = dlsym(RTLD_DEFAULT, "CGSSetWorkspace"); win = dlsym(RTLD_DEFAULT, "CGSGetWindowWorkspace"); init = 1; }
    if (!cl_is_105() || !cur || !set || !win || !cl_tbe_cid || cur(cl_tbe_cid, &now)) return;
    for (i = 0; i < cl_nwowner; i++) {
        int w = 0;   /* a window that was never shown has no space (error 1001); one in another space isn't "ordered in" */
        if (cl_wowner[i].low != low || win(cl_tbe_cid, cl_wowner[i].wid, &w) || w <= 0) continue;
        if (w == now) return;
        if (w < 1000) to = w;     /* larger: on every space */
    }
    if (!to) return;
    CFPreferencesAppSynchronize(CFSTR("com.apple.dock"));
    if (!CFPreferencesGetAppBooleanValue(CFSTR("workspaces-auto-swoosh"), CFSTR("com.apple.dock"), &ok) && ok) return;
    fprintf(stderr, "[classicus] child %lx is in space %d, not %d: %ld\n", (unsigned long)low, to, now, (long)set(cl_tbe_cid, to));
}
/* Has this Mac OS 9 application a window on screen? The Finder's desktop (as large as the display) doesn't count. */
static int cl_has_window(UInt32 low)
{
    int i, n = 0; CGRect d = CGDisplayBounds(CGMainDisplayID());
    for (i = 0; cl_tbe_cid && i < cl_nwowner; i++) {
        CGRect r; unsigned char in = 0;
        if (cl_wowner[i].low != low || CGSWindowIsOrderedIn(cl_tbe_cid, cl_wowner[i].wid, &in) || !in || CGSGetWindowBounds(cl_tbe_cid, cl_wowner[i].wid, &r)) continue;
        if ((r.size.width >= d.size.width && r.size.height >= d.size.height - 40) || r.size.width < 40 || r.size.height < 12) continue;
        n++;
    }
    return n;
}
/* The Mac OS 9 Finder has no "New Window", and its desktop with the disks is behind Mac OS X's. Open the window of the disk
   Mac OS 9 is on, as a double-click on it does; with if_none only if the Finder has no window yet. Starts the Finder if needed. */
static void cl_finder_window(int if_none)
{
    struct cl_child *k = 0; struct statfs f; char sys[1024]; int i, t, n = 0;
    for (t = 0; t < 300; t++) {
        for (i = 0, k = 0; i < 256 && !k; i++) if (cl_kids[i].used && cl_kids[i].type == 'FNDR' && cl_kids[i].creator != 'bbox') k = &cl_kids[i];
        if (k && k->aeport) break;
        if (if_none) return;
        if (!t && !cl_real_finder()) { fprintf(stderr, "[classicus] the Mac OS 9 Finder is turned off; no window\n"); return; }
        if (!t) { cl_finder_start(); TBE_DoServiceRequests(); }
        usleep(100000);
    }
    if (!k || !k->aeport) return;
    if (t) sleep(3);      /* it has just started */
    cl_front_request(k->low);
    if (if_none && (n = cl_has_window(k->low))) return;
    classic_sysfolder_path(sys, sizeof sys);
    if (statfs(sys, &f)) return;
    fprintf(stderr, "[classicus] Mac OS 9 Finder window for \"%s\": %ld\n", f.f_mntonname, (long)cl_send_odoc(k, f.f_mntonname));
}
static void cl_child_to_front(UInt32 low)
{
    cl_front_low = low; cl_space_follow(low);
    if (!cl_synth_on()) return;
    if (cl_tbe_is_front() && cl_front_on_tbe == 1) {
        /* When the last Mac OS 9 application quits, TBE hides its menu bar (the Finder stand-in has none) and only
           shows it again on activation. Classic stays the front host process here, so no activation arrives:
           send one (deactivate + activate) so the next application gets its menu bar. */
        unsigned char oi = 1;
        if (cl_mbar_wid && cl_tbe_cid && CGSWindowIsOrderedIn(cl_tbe_cid, cl_mbar_wid, &oi) == 0 && !oi) {
            fprintf(stderr, "[classicus] menu bar hidden while Classic is front: re-activating\n");
            cl_synth(0x13, 0, low); cl_synth(0x14, 0, cl_last_host.lowLongOfPSN);
        }
        cl_raise_windows(); cl_synth(0x15, 2, low); cl_poke(); }
    else { ProcessSerialNumber s; cl_self_psn(); s = cl_self; SetFrontProcess(&s); }
}
static int cl_own_flush(long cid, CGRect dirty);
static int cl_lut_dirty_ext(void);
static int cl_leopard_gfx;
static void *cl_refresh_thread(void *arg)
{
    const char *v = cfg_get("CLASSICUS_REFRESH_MS"); int ms = v ? atoi(v) : 500;
    if (ms <= 0) return 0;
    for (;;) { int k; for (k = 0; k < ms && !cl_lut_dirty_ext(); k += 25) usleep(25000); if (cl_leopard_gfx && cl_tbe_cid) cl_own_flush(cl_tbe_cid, CGRectMake(-16384, -16384, 32768, 32768)); }
    return 0;
}
static int cl_kids_used(int i) { return cl_kids[i].used && cl_app_type(cl_kids[i].type) && cl_kids[i].creator != 'bbox'; }
static struct cl_child *cl_kid_at(int i) { return &cl_kids[i]; }
static UInt32 cl_kid_low(int i) { return cl_kids[i].low; }
static OSType cl_kid_type(int i) { return cl_kids[i].type; }
/* Hidden Mac OS 9 applications. Mac OS 9 hides an application itself (its menu's Hide, or our service request) and reports
   it by setting attribute 0x400000 of the process; 10.4 then tells every application (notifications 0x20 hidden, 0x40 shown). */
static UInt32 cl_hid[64];
static int cl_child_hidden(UInt32 low) { int i; for (i = 0; i < 64; i++) if (low && cl_hid[i] == low) return 1; return 0; }
static void cl_set_hidden(UInt32 low, int on)
{
    int i, was = cl_child_hidden(low);
    if (was == !!on) return;
    for (i = 0; i < 64; i++) if (cl_hid[i] == (on ? 0 : low)) { cl_hid[i] = on ? low : 0; break; }
    fprintf(stderr, "[classicus] child %lx %s\n", (unsigned long)low, on ? "hidden" : "shown");
    cl_synth(0x15, on ? 0x20 : 0x40, low); cl_poke();
    cl_tell_proxy(low, on);
    if (on && low == cl_front_low && cl_front_on_tbe == 1) {   /* as on 10.4, the application that was in front before comes forward */
        ProcessSerialNumber h = cl_last_host; if (h.lowLongOfPSN || h.highLongOfPSN) SetFrontProcess(&h); }
}
static int cl_is_child(UInt32 low) { return cl_kid(low) != 0; }
static void cl_front_request(unsigned long low)
{
    if (!cl_kid((UInt32)low)) return;
    cl_front_low = (UInt32)low; cl_space_follow((UInt32)low);
    if (cl_tbe_is_front() && cl_front_on_tbe == 1) { cl_raise_windows(); cl_synth(0x15, 2, (UInt32)low); cl_poke(); }
    else { ProcessSerialNumber s; cl_self_psn(); s = cl_self; SetFrontProcess(&s); }   /* the watcher then tells Mac OS 9 */
}
static void classicus_start_synth(void)
{
    pthread_t th; if (!cl_synth_on()) return;
    pthread_create(&th, 0, cl_front_thread, 0);
    pthread_create(&th, 0, cl_poll_thread, 0);
    pthread_create(&th, 0, cl_refresh_thread, 0);
}

extern long CPSGetProcessInfo(long,long,long,long,long,long,long,long);
static long cl_CPSGetProcessInfo(long a,long b,long c,long d,long e,long f,long g,long h)
{
    const ProcessSerialNumber *p = (const ProcessSerialNumber *)a; struct cl_child *k;
    if (cl_is_fake(p) && (k = cl_kid(p->lowLongOfPSN))) {
        long r; cl_self_psn();
        r = CPSGetProcessInfo((long)&cl_self, b, c, d, e, f, g, h);
        if (b) { UInt32 *w = (UInt32 *)b; w[0] = cl_self.highLongOfPSN; w[1] = cl_h2m(cl_self.lowLongOfPSN); w[4] = 0; /* flavour: 0 = Classic (TBE itself has 2). Mac OS 9 asks through BAL 0x162c (TBE 0x5e060408) whether a Classic process is in front and closes click-to-open menus if not */ w[6] = k->type; w[7] = k->creator; w[8] = 0xffffffff; }
        if (e) { UInt32 *w = (UInt32 *)e; w[0] = 0; w[1] = k->low; }
        if (f && g > 0) strlcpy((char *)f, k->name, (size_t)g);
        return r == 0 ? 0 : r;
    }
    { CL_PSN_IN(a) long r = CPSGetProcessInfo(a,b,c,d,e,f,g,h); if (r == 0) { cl_psn_out(b); cl_psn_out(e); } return r; }
}
DYLD_INTERPOSE(cl_CPSGetProcessInfo, CPSGetProcessInfo)
#define CL_PSN_REDIRECT(fn) extern long fn(long,long,long,long,long,long,long,long); \
static long cl_##fn(long a,long b,long c,long d,long e,long f,long g,long h) { \
    if (cl_is_fake((const ProcessSerialNumber *)a)) { cl_self_psn(); { long r = fn((long)&cl_self,b,c,d,e,f,g,h); \
      static int n; if (n++ < 5) fprintf(stderr, "[cps] " #fn "(child %lx -> TBE) = %ld\n", ((const ProcessSerialNumber *)a)->lowLongOfPSN, r); return 0; } } \
    { CL_PSN_IN(a) return fn(a,b,c,d,e,f,g,h); } } \
DYLD_INTERPOSE(cl_##fn, fn)
extern long CPSSignalAppReady(long,long,long,long,long,long,long,long);
static long cl_CPSSignalAppReady(long a,long b,long c,long d,long e,long f,long g,long h)
{
    const ProcessSerialNumber *p = (const ProcessSerialNumber *)a;
    if (cl_is_fake(p)) { struct cl_child *k = cl_kid(p->lowLongOfPSN); long r; cl_self_psn(); r = CPSSignalAppReady((long)&cl_self,b,c,d,e,f,g,h);
        fprintf(stderr, "[cps] CPSSignalAppReady(child %lx) = %ld\n", (unsigned long)p->lowLongOfPSN, r);
        if (k && cl_app_type(k->type) && k->creator != 'bbox') cl_child_to_front(p->lowLongOfPSN);
        if (k && (k->type == 'FNDR' && k->creator == 'bbox') && k->creator == 'bbox') { if (cl_real_finder()) cl_finder_start(); cl_mark_ready(p->lowLongOfPSN); fprintf(stderr, "[classicus] Mac OS 9 is ready\n"); }
        return 0; }
    { CL_PSN_IN(a) return CPSSignalAppReady(a,b,c,d,e,f,g,h); }
}
DYLD_INTERPOSE(cl_CPSSignalAppReady, CPSSignalAppReady)
/* Mac OS 9's application menu (Hide <application>, Hide Others, Show All) asks the host, which on 10.4 sends the request
   back to Classic for each of its applications. 10.5 knows only TBE: do that part here. */
static void cl_say(const char *cmd, UInt32 low)
{
    char b[64]; int fd, n; const char *p = cl_fifo_path();
    n = snprintf(b, sizeof b, "%s %lx\n", cmd, (unsigned long)low);
    if ((fd = open(p, O_WRONLY | O_NONBLOCK | O_NOFOLLOW)) >= 0) { write(fd, b, n); close(fd); }
}
/* the host's own applications: 10.5 refuses the all-in-one requests from TBE (1010) */
static void cl_host_show_all(int show)
{
    ProcessSerialNumber p = { 0, kNoProcess };
    while (GetNextProcess(&p) == 0) {
        ProcessInfoRec i; memset(&i, 0, sizeof i); i.processInfoLength = sizeof i;
        if (GetProcessInformation(&p, &i) || (i.processMode & modeOnlyBackground) || cl_skip_self(&p)) continue;   /* the stand-ins follow their applications */
        if (!!IsProcessVisible(&p) != show) ShowHideProcess(&p, show);
    }
}
extern long CPSPostShowReq(long,long,long,long,long,long,long,long);
extern long CPSPostHideReq(long,long,long,long,long,long,long,long);
extern long CPSPostHideMostReq(long,long,long,long,long,long,long,long);
extern long CPSPostShowAllReq(long,long,long,long,long,long,long,long);
static long cl_CPSPostShowReq(long a,long b,long c,long d,long e,long f,long g,long h)
{
    if (cl_is_fake((const ProcessSerialNumber *)a)) { cl_say("!show", ((const ProcessSerialNumber *)a)->lowLongOfPSN); return 0; }
    { CL_PSN_IN(a) return CPSPostShowReq(a,b,c,d,e,f,g,h); }
}
DYLD_INTERPOSE(cl_CPSPostShowReq, CPSPostShowReq)
static long cl_CPSPostHideReq(long a,long b,long c,long d,long e,long f,long g,long h)
{
    if (cl_is_fake((const ProcessSerialNumber *)a)) { cl_say("!hide", ((const ProcessSerialNumber *)a)->lowLongOfPSN); return 0; }
    { CL_PSN_IN(a) return CPSPostHideReq(a,b,c,d,e,f,g,h); }
}
DYLD_INTERPOSE(cl_CPSPostHideReq, CPSPostHideReq)
static long cl_CPSPostHideMostReq(long a,long b,long c,long d,long e,long f,long g,long h)
{
    UInt32 low = 0; int i; long r;
    if (cl_is_fake((const ProcessSerialNumber *)a)) {
        low = ((const ProcessSerialNumber *)a)->lowLongOfPSN; cl_self_psn();
        cl_keep_low = low; cl_keep_until = time(0) + 3;     /* its Dock stand-in is one of the "others" for the host */
        if ((r = CPSPostHideMostReq((long)&cl_self,b,c,d,e,f,g,h)) != 0) cl_host_show_all(0);
        cl_keep_step = 12;
    } else { CL_PSN_IN(a) r = CPSPostHideMostReq(a,b,c,d,e,f,g,h); }
    fprintf(stderr, "[cps] hide others than %lx = %ld\n", (unsigned long)low, r);
    for (i = 0; i < 256; i++) if (cl_kids_used(i) && cl_kid_low(i) != low) cl_say("!hide", cl_kid_low(i));
    return 0;
}
DYLD_INTERPOSE(cl_CPSPostHideMostReq, CPSPostHideMostReq)
static long cl_CPSPostShowAllReq(long a,long b,long c,long d,long e,long f,long g,long h)
{
    int i; long r = CPSPostShowAllReq(a,b,c,d,e,f,g,h);
    fprintf(stderr, "[cps] show all = %ld\n", r); if (r) cl_host_show_all(1);
    for (i = 0; i < 64; i++) if (cl_hid[i]) cl_say("!show", cl_hid[i]);
    return 0;
}
DYLD_INTERPOSE(cl_CPSPostShowAllReq, CPSPostShowAllReq)
CL_PSN_REDIRECT(CPSBringNextToFront)
extern long CPSSetProcessAttributesForPSN(long,long,long,long,long,long,long,long);
static long cl_CPSSetProcessAttributesForPSN(long a,long b,long c,long d,long e,long f,long g,long h)
{
    if (cl_is_fake((const ProcessSerialNumber *)a)) {
        UInt32 low = ((const ProcessSerialNumber *)a)->lowLongOfPSN;
        if (b & 0x400000) cl_set_hidden(low, 1); else if (c & 0x400000) cl_set_hidden(low, 0);
        b &= ~0x400000; c &= ~0x400000;     /* one Mac OS 9 application, not all of Classic */
        if (!b && !c) return 0;
        cl_self_psn(); CPSSetProcessAttributesForPSN((long)&cl_self,b,c,d,e,f,g,h); return 0;
    }
    { CL_PSN_IN(a) return CPSSetProcessAttributesForPSN(a,b,c,d,e,f,g,h); }
}
DYLD_INTERPOSE(cl_CPSSetProcessAttributesForPSN, CPSSetProcessAttributesForPSN)
extern long CPSSetFrontProcess(long,long,long,long,long,long,long,long);
static long cl_CPSSetFrontProcess(long a,long b,long c,long d,long e,long f,long g,long h)
{
    const ProcessSerialNumber *p = (const ProcessSerialNumber *)a;
    if (cl_is_fake(p)) { int was = cl_tbe_is_front() && cl_front_on_tbe == 1; long r = 0; cl_self_psn();
        if (!was) r = CPSSetFrontProcess((long)&cl_self,b,c,d,e,f,g,h);
        fprintf(stderr, "[cps] CPSSetFrontProcess(child %lx -> TBE) = %ld\n", (unsigned long)p->lowLongOfPSN, r);
        cl_child_to_front(p->lowLongOfPSN); return 0; }
    { CL_PSN_IN(a) return CPSSetFrontProcess(a,b,c,d,e,f,g,h); }
}
DYLD_INTERPOSE(cl_CPSSetFrontProcess, CPSSetFrontProcess)
extern long CPSGetFrontProcess(long,long,long,long,long,long,long,long);
static long cl_CPSGetFrontProcess(long a,long b,long c,long d,long e,long f,long g,long h)
{
    long r = CPSGetFrontProcess(a,b,c,d,e,f,g,h); ProcessSerialNumber *p = (ProcessSerialNumber *)a;
    cl_self_psn();
    if (r == 0 && p && p->highLongOfPSN == cl_self.highLongOfPSN && p->lowLongOfPSN == cl_self.lowLongOfPSN && cl_front_low && cl_kid(cl_front_low)) { p->highLongOfPSN = 0; p->lowLongOfPSN = cl_front_low; }
    if (r == 0) cl_psn_out(a);
    return r;
}
DYLD_INTERPOSE(cl_CPSGetFrontProcess, CPSGetFrontProcess)
extern long CPSUnregisterChild(long,long,long,long,long,long,long,long);
static long cl_CPSUnregisterChild(long a,long b,long c,long d,long e,long f,long g,long h)
{
    const ProcessSerialNumber *p = (const ProcessSerialNumber *)a; struct cl_child *k;
    if (cl_is_fake(p)) { if ((k = cl_kid(p->lowLongOfPSN))) { fprintf(stderr, "[classicus] child %lx (%s) exited\n", (unsigned long)k->low, k->name); k->used = 0; }
        cl_write_apps_file();
        { int i, m = 0; for (i = 0; i < cl_nwowner; i++) if (cl_wowner[i].low == p->lowLongOfPSN) {
              if (cl_tbe_cid) CGSOrderWindow(cl_tbe_cid, cl_wowner[i].wid, 0, 0, 0, 0, 0, 0);
              cl_wowner[i] = cl_wowner[--cl_nwowner]; i--; m++; }
          if (m) fprintf(stderr, "[classicus]   ordered out %d window(s) of the child\n", m); }
        if (cl_front_low == p->lowLongOfPSN) cl_front_low = 0; return 0; }
    { CL_PSN_IN(a) return CPSUnregisterChild(a,b,c,d,e,f,g,h); }
}
DYLD_INTERPOSE(cl_CPSUnregisterChild, CPSUnregisterChild)

/* Private AE server check-in for a (Classic child) process. Logged; see classic child faking. */
extern long aeCheckinApp(long,long,long,long,long,long,long,long);
static long cl_aeCheckinApp(long a,long b,long c,long d,long e,long f,long g,long h)
{
    long r;
    if (cl_is_fake((const ProcessSerialNumber *)a)) {
        mach_port_t port = MACH_PORT_NULL;
        mach_port_allocate(mach_task_self(), MACH_PORT_RIGHT_RECEIVE, &port);
        mach_port_insert_right(mach_task_self(), port, port, MACH_MSG_TYPE_MAKE_SEND);
        if (e) *(UInt32 *)e = 0;
        { struct cl_child *k = cl_kid(((const ProcessSerialNumber *)a)->lowLongOfPSN); if (k) k->aeport = port; }
        fprintf(stderr, "[cps] aeCheckinApp(child %lx) faked -> port 0x%x\n", ((const ProcessSerialNumber *)a)->lowLongOfPSN, port);
        return port;
    }
    { CL_PSN_IN(a) r = aeCheckinApp(a,b,c,d,e,f,g,h); }
    fprintf(stderr, "[cps] aeCheckinApp(psn %lx.%lx, 0x%lx, name, 0x%lx, out=0x%lx) = 0x%lx  out=%lx\n",
        a ? ((unsigned long *)a)[0] : 0, a ? ((unsigned long *)a)[1] : 0, b, d, e, r, e ? *(unsigned long *)e : 0);
    if (c) { char t[256] = ""; CFStringGetCString((CFStringRef)c, t, sizeof t, kCFStringEncodingUTF8); fprintf(stderr, "[cps]   name \"%s\"\n", t); }
    return r;
}
DYLD_INTERPOSE(cl_aeCheckinApp, aeCheckinApp)

/* ---- window-server event log: TBE's events come through CGSGetNextEventRecordFromMessage ----
   record: +8 type (0x15 = process notification), +0x6c subtype, +0x70/+0x74 PSN */
extern long CGSGetNextEventRecordFromMessage(long,long,long,long,long,long,long,long);
static void cl_log_evt(const char *src, const unsigned char *rec)
{
    static int lim = -1, n; UInt32 t = *(UInt32 *)(rec + 8);
    if (lim < 0) { const char *v = cfg_get("CLASSICUS_EVT_LOG"); lim = v ? atoi(v) : 0; }
    if (!lim || n >= lim) return;
    if (!(t == 0x15 || t == 0x13 || t == 0x14 || cfg_get("CLASSICUS_EVT_ALL"))) return;
    n++;
    { struct timeval tv; gettimeofday(&tv, 0); fprintf(stderr, "%ld.%03d ", (long)tv.tv_sec % 1000, (int)(tv.tv_usec / 1000)); }
    fprintf(stderr, "[evt:%s] type 0x%lx sub 0x%x psn %lx.%lx loc %d,%d\n", src, (unsigned long)t, *(UInt16 *)(rec + 0x6c),
        (unsigned long)*(UInt32 *)(rec + 0x70), (unsigned long)*(UInt32 *)(rec + 0x74), (int)*(float *)(rec + 0xc), (int)*(float *)(rec + 0x10));
    if (cfg_get("CLASSICUS_EVT_DUMP")) dump_mem("evt", (long)rec, 0xa0);
}
/* Pull everything pending from TBE's own connection and from the process's default connection (where 10.5
   routes keyboard, mouse-up/drag and process notifications), merge by timestamp (+0x18), and queue it. */
static void cl_gather(long cid, long len)
{
    static unsigned char tmp[64][0xac]; int nt = 0, i, j, k; long dcid = 0;
    static int fwd = -1;
    if (fwd < 0) { const char *v = cfg_get("CLASSICUS_EVT_FORWARD"); fwd = v ? atoi(v) : 1; }
    if (len > 0xac) len = 0xac;
    for (k = 0; k < 2; k++) {
        long c2 = k == 0 ? cid : (fwd ? (dcid = _CGSDefaultConnection()) : 0);
        if (!c2 || (k == 1 && c2 == cid)) continue;
        while (nt < 64) {
            memset(tmp[nt], 0, 0xac);
            if (CGSGetNextEventRecord(c2, tmp[nt], len) != 0 || *(UInt32 *)(tmp[nt] + 8) == 0) break;
            {   /* Mouse events that 10.5 routes to the default connection (mouse-up, drags, moves) carry that
                   connection's window number (+0x2c, +0x64), not the TBE window the mouse went down in. Mac OS 9
                   then never sees the button come up in the window it is tracking - menus (the Apple menu, sticky
                   menus) and drags misbehave. Give them the window of the last mouse-down, as 10.4 does. */
                static UInt32 down_wid; UInt32 t = *(UInt32 *)(tmp[nt] + 8);
                if (k == 0 && (t == 1 || t == 3 || t == 25)) down_wid = *(UInt32 *)(tmp[nt] + 0x2c);
                else if (k == 1 && down_wid && (t == 2 || t == 4 || t == 5 || t == 6 || t == 7 || t == 26 || t == 27)) {
                    *(UInt32 *)(tmp[nt] + 0x2c) = down_wid; *(UInt32 *)(tmp[nt] + 0x64) = down_wid; }
            }
            {   /* 10.4 gives a mouse-down and its mouse-up the same event number (+0x6c) and click count (+0x70); 10.5
                   can leave them 0 (seen with posted events). Pair them up. */
                static UInt32 num = 1, d_num, d_clicks; UInt32 *q = (UInt32 *)tmp[nt], t = q[2];
                if (t == 1 || t == 3 || t == 25) { if (!q[0x6c / 4]) q[0x6c / 4] = ++num; if (!q[0x70 / 4]) q[0x70 / 4] = 1; d_num = q[0x6c / 4]; d_clicks = q[0x70 / 4]; }
                else if ((t == 2 || t == 4 || t == 26) && d_num) { q[0x6c / 4] = d_num; if (!q[0x70 / 4]) q[0x70 / 4] = d_clicks; }
            }
            cl_log_evt(k ? "dflt" : "tbe", tmp[nt]);
            nt++;
        }
    }
    if (!nt) return;
    /* stable insertion sort by 64-bit timestamp */
    for (i = 1; i < nt; i++) {
        unsigned char x[0xac]; unsigned long long tx; memcpy(x, tmp[i], 0xac); tx = *(unsigned long long *)(x + 0x1c);
        for (j = i; j > 0 && *(unsigned long long *)(tmp[j-1] + 0x1c) > tx; j--) memcpy(tmp[j], tmp[j-1], 0xac);
        memcpy(tmp[j], x, 0xac);
    }
    memcpy(cl_last_rec, tmp[nt-1], 0xac); cl_have_last = 1;
    pthread_mutex_lock(&cl_sqm);
    for (i = 0; i < nt; i++) if (((cl_sq_t + 1) & CL_SQ_MASK) != cl_sq_h) { memcpy(cl_sq[cl_sq_t], tmp[i], 0xac); cl_sq_t = (cl_sq_t + 1) & CL_SQ_MASK; }
    pthread_mutex_unlock(&cl_sqm);
}
static long cl_CGSGetNextEventRecordFromMessage(long a,long b,long c,long d,long e,long f,long g,long h)
{
    mach_msg_header_t *mh = (mach_msg_header_t *)b;
    static int merge = -1;
    if (merge < 0) { const char *v = cfg_get("CLASSICUS_EVT_MERGE"); merge = v ? atoi(v) : 1; }
    if (!cl_tbe_cid) cl_tbe_cid = a;
    if (mh && (unsigned long)mh > 0x1000) {
        if (mh->msgh_id == CL_POKE_ID) cl_poke_pending = 0;
        else if (!cl_evt_port && mh->msgh_local_port) { cl_evt_port = mh->msgh_local_port; fprintf(stderr, "[synth] event port %x (msg id %d)\n", cl_evt_port, mh->msgh_id); }
    }
    if (!merge) {
        long r = CGSGetNextEventRecordFromMessage(a,b,c,d,e,f,g,h);
        if (r == 0 && c && *(UInt32 *)(c + 8)) { cl_log_evt("tbe", (unsigned char *)c); memcpy(cl_last_rec, (void *)c, 0xac); cl_have_last = 1; return r; }
        if (c && cl_synth_pop((void *)c)) return 0;
        return r;
    }
    if (!c) return CGSGetNextEventRecordFromMessage(a,b,c,d,e,f,g,h);
    cl_gather(a, d);
    if (cl_synth_pop((void *)c)) {
        if (*(UInt32 *)(c + 8) == 2 && cfg_get("CLASSICUS_UP_BALWIN")) bal_window = atoi(cfg_get("CLASSICUS_UP_BALWIN"));   /* trace what Mac OS 9 does after a mouse-up */
        static int pn; if (cfg_get("CLASSICUS_SYNTH_LOG") && pn++ < 400) fprintf(stderr, "[deliver] type 0x%lx sub 0x%x psn %lx\n", (unsigned long)*(UInt32 *)(c + 8), *(UInt16 *)(c + 0x6c), (unsigned long)*(UInt32 *)(c + 0x74));
        return 0;
    }
    memset((void *)c, 0, d > 0xac ? 0xac : d);   /* null event ends TBE's read loop */
    return 0;
}
DYLD_INTERPOSE(cl_CGSGetNextEventRecordFromMessage, CGSGetNextEventRecordFromMessage)
/* CLASSICUS_INPUT_LOG=n: log what the input-state calls answer, when an answer changes */
static int cl_input_log(void) { static int v = -1; if (v < 0) { const char *s = cfg_get("CLASSICUS_INPUT_LOG"); v = s ? atoi(s) : 0; } return v; }
#define CL_INLOG(fn) extern long fn(long,long,long,long,long,long,long,long); \
static long cl_##fn(long a,long b,long c,long d,long e,long f,long g,long h) { \
    long r = fn(a,b,c,d,e,f,g,h); static long last = 0x12345678; static int n; \
    if (cl_input_log() && r != last && n++ < cl_input_log()) { last = r; fprintf(stderr, "[input] " #fn "(%lx, %lx, %lx, %lx) = %lx\n", a, b, c, d, r); } return r; } \
DYLD_INTERPOSE(cl_##fn, fn)
CL_INLOG(CGSInputKeyState)
CL_INLOG(CGSInputModifierKeyState)
CL_INLOG(CGSCurrentKeyboardEventSeed)
CL_INLOG(NXOpenEventStatus)
CL_INLOG(NXEventSystemInfo)
CL_INLOG(CGSShieldCursor)
CL_INLOG(CGSWarpCursorPosition)
CL_INLOG(CGSHardwareCursorActive)
extern long CGSGetCurrentCursorLocation(long, void *);
static long cl_CGSGetCurrentCursorLocation(long cid, void *pt)
{
    long r = CGSGetCurrentCursorLocation(cid, pt); static int n; static float lx = -1, ly = -1;
    if (cfg_get("CLASSICUS_CURSOR_LOG") && pt && (((float *)pt)[0] != lx || ((float *)pt)[1] != ly) && n++ < 300) {
        lx = ((float *)pt)[0]; ly = ((float *)pt)[1];
        { struct timeval tv; gettimeofday(&tv, 0); fprintf(stderr, "%ld.%03d [cursor] CGSGetCurrentCursorLocation(%lx) = %ld -> %.0f,%.0f\n", (long)tv.tv_sec % 1000, (int)(tv.tv_usec / 1000), cid, r, lx, ly); } }
    return r;
}
DYLD_INTERPOSE(cl_CGSGetCurrentCursorLocation, CGSGetCurrentCursorLocation)
/* ---- Classic buffering (Classic draws into the framebuffer; the window server buffers that for its windows) ---- */
#define CL_LOGWRAP(fn, lim) extern long fn(long,long,long,long,long,long,long,long); \
static long cl_##fn(long a,long b,long c,long d,long e,long f,long g,long h) { \
    long r = fn(a,b,c,d,e,f,g,h); static int n, bad; \
    if (cfg_get("CLASSICUS_GFX_LOG") && (n++ < (lim) || (r && bad++ < 20))) \
        fprintf(stderr, "[gfx] " #fn "(%lx, %lx, %lx, %lx, %lx) = %ld (0x%lx)\n", a, b, c, d, e, r, r); \
    return r; } \
DYLD_INTERPOSE(cl_##fn, fn)
/* On 10.5, keep the window server out of Classic mode: its Classic code paths write window contents straight to
   the screen when Classic windows change (stale pixels end up in the Dock's retained full-screen layer).
   The shim draws Classic's buffer into the windows itself. */
extern long CGSSetClassicBufferingMode(long,long,long,long,long,long,long,long);
static long cl_CGSSetClassicBufferingMode(long a,long b,long c,long d,long e,long f,long g,long h)
{
    static int skip = -1; long r;
    if (skip < 0) { const char *v = cfg_get("CLASSICUS_NO_SERVER_CLASSIC"); SInt32 gv = 0; Gestalt(gestaltSystemVersion, &gv); skip = v ? atoi(v) : (gv >= 0x1050); }
    r = skip ? 0 : CGSSetClassicBufferingMode(a,b,c,d,e,f,g,h);
    if (cfg_get("CLASSICUS_GFX_LOG")) fprintf(stderr, "[gfx] CGSSetClassicBufferingMode(%lx, %ld) = %ld%s\n", a, b, r, skip ? " (not sent to the window server)" : "");
    return r;
}
DYLD_INTERPOSE(cl_CGSSetClassicBufferingMode, CGSSetClassicBufferingMode)
CL_LOGWRAP(CGSIsClassicBuffered, 20)
/* 10.5 CoreGraphics refuses CGSSetClassicWindowFlushMode (1010) unless a private "classic enabled" byte is set;
   nothing in 10.5 sets it, so TBE falls back to unbuffered direct-to-framebuffer drawing. Set it ourselves. */
extern long CGSSetClassicWindowFlushMode(long,long,long,long,long,long,long,long);
/* cl_leopard_gfx: set when 10.5 CoreGraphics needed the flush-mode fix (declared above) */
static long cl_CGSSetClassicWindowFlushMode(long a,long b,long c,long d,long e,long f,long g,long h)
{
    long r = CGSSetClassicWindowFlushMode(a,b,c,d,e,f,g,h);
    const char *v = cfg_get("CLASSICUS_FORCE_FLUSHMODE");
    if (r == 1010 && (!v || atoi(v))) {
        unsigned char *fn = (unsigned char *)CGSSetClassicWindowFlushMode; UInt32 *ins = (UInt32 *)fn;
        /* expect: mfspr r0,lr ; bcl 20,31,+4 ; mfspr r10,lr ; mtspr lr,r0 ; addis r2,r10,HI ; lbz r0,LO(r2) */
        if (ins[0] == 0x7c0802a6 && ins[1] == 0x429f0005 && (ins[4] >> 16) == 0x3c4a && (ins[5] >> 16) == 0x8802) {
            long hi = (short)(ins[4] & 0xffff), lo = (short)(ins[5] & 0xffff);
            unsigned char *flag = fn + 8 + (hi << 16) + lo;
            *flag = 1; cl_leopard_gfx = 1; r = CGSSetClassicWindowFlushMode(a,b,c,d,e,f,g,h);
            fprintf(stderr, "[gfx] forced classic flush flag at %p; CGSSetClassicWindowFlushMode(%ld) = %ld\n", flag, a, r);
        } else fprintf(stderr, "[gfx] CGSSetClassicWindowFlushMode: unexpected code %08lx %08lx %08lx %08lx\n", (unsigned long)ins[0], (unsigned long)ins[1], (unsigned long)ins[4], (unsigned long)ins[5]);
    }
    if (cfg_get("CLASSICUS_GFX_LOG")) fprintf(stderr, "[gfx] CGSSetClassicWindowFlushMode(%lx) = %ld\n", a, r);
    return r;
}
DYLD_INTERPOSE(cl_CGSSetClassicWindowFlushMode, CGSSetClassicWindowFlushMode)
/* ---- Own Classic flush. 10.5's window server blits the Classic buffer straight to the screen inside the shape,
   on top of whatever window is there (Dock's full-screen layer, Finder windows), and the compositor then paints
   over it. Instead, copy the dirty part of the Classic buffer into TBE's own windows through window contexts. ---- */
extern long CGSFlushClassicShape(long,long,long,long,long,long,long,long);
extern long CGSBoundingShapeGetRegion(long shape, long *region);
extern long CGSGetRegionBounds(long region, CGRect *r);
extern long CGSReleaseRegion(long region);
extern long CGSGetOnScreenWindowList(long cid, long target, long count, long *list, long *outCount);
extern long CGSGetWindowList(long cid, long target, long count, long *list, long *outCount);
extern long CGSWindowIsOrderedIn(long cid, long wid, unsigned char *out);
extern long CGSGetWindowBounds(long cid, long wid, CGRect *r);
extern CGContextRef CGWindowContextCreate(long cid, long wid, void *opts);
/* ---- 256 and thousands of colours ----
   Old programs switch the display to 256 colours. Really doing that gives every Mac OS X window wrong colours (and on 10.5
   nothing reaches the screen that Classic draws), so the display stays at millions: Mac OS 9 sees the mode it asked for, draws
   into the shadow framebuffer in that format, and the flush converts it with the palette Mac OS 9 has set. Only a change of
   resolution reaches the hardware. CLASSICUS_VIRTUAL_DEPTH=0 turns this off. */
extern long CGSConfigureDisplayMode(void *cfg, long disp, long mode);
extern long CGSConfigureDisplayOrigin(void *cfg, long disp, long x, long y);
extern long CGSCompleteDisplayConfiguration(void *cfg);
extern long CGSCancelDisplayConfiguration(void *cfg);
extern long CGSGetCurrentDisplayMode(long disp, long *mode);
extern long CGSGetDisplayModeDescriptionOfLength(long disp, long i, long *desc, long len);
extern long CGSGetDisplayPixelEncoding(long disp, char *out);
extern long CGSSetDisplayPalette(long disp, void *pal);
extern CGDeviceColor CGSPaletteGetColorAtIndex(void *pal, int i);
extern long CGSRegisterNotifyProc(void (*proc)(int, void *, unsigned, void *), int type, void *arg);
struct cl_dmode { long id, w, h, bpp, hz; };
/* What Mac OS 9 knows about a display. Each has its own framebuffer, row size, depth, modes and palette. */
struct cl_disp {
    long id; int used;
    void *base; long rowbytes, depth; size_t size; void *shadow;   /* Mac OS 9's framebuffer (depth: CGSGetDisplayDepth's code) */
    struct cl_dmode dm[256]; int ndm;
    volatile int vdepth;                       /* bytes per pixel Mac OS 9 sees, 0 = the real ones */
    volatile long vmode, vreal, vw;            /* the mode Mac OS 9 thinks is on, the real one behind it, its width */
    int vpend, vnoop; struct cl_dmode vnew; long vnewreal;
    UInt32 lut[256]; volatile int lut_dirty;
};
#define CL_NDISP 8
static struct cl_disp cl_disps[CL_NDISP]; static pthread_mutex_t cl_dispm = PTHREAD_MUTEX_INITIALIZER;
static struct cl_disp *cl_disp_for(long id)
{
    int i; struct cl_disp *D = 0;
    pthread_mutex_lock(&cl_dispm);
    for (i = 0; i < CL_NDISP && !D; i++) if (cl_disps[i].used && cl_disps[i].id == id) D = &cl_disps[i];
    for (i = 0; i < CL_NDISP && !D; i++) if (!cl_disps[i].used) { D = &cl_disps[i]; D->id = id; D->used = 1; }
    pthread_mutex_unlock(&cl_dispm);
    return D ? D : &cl_disps[CL_NDISP - 1];
}
static CGRect cl_all_displays(void)
{
    CGDirectDisplayID d[16]; CGDisplayCount n = 0, i; CGRect u = CGDisplayBounds(CGMainDisplayID());
    if (CGGetActiveDisplayList(16, d, &n) == 0) for (i = 0; i < n; i++) u = CGRectUnion(u, CGDisplayBounds(d[i]));
    return u;
}
static int cl_vcfgreal, cl_vbusy;
static void (*cl_np[2])(int, void *, unsigned, void *); static void *cl_npa[2];
static int cl_is_105(void);
static int cl_vd_on(void) { static int on = -1; if (on < 0) { const char *v = cfg_get("CLASSICUS_VIRTUAL_DEPTH"); on = cl_is_105() && !(v && !atoi(v)); } return on; }
static long cl_CGSRegisterNotifyProc(void (*proc)(int, void *, unsigned, void *), int type, void *arg)
{ if (type == 100 || type == 101) { cl_np[type - 100] = proc; cl_npa[type - 100] = arg; } return CGSRegisterNotifyProc(proc, type, arg); }
DYLD_INTERPOSE(cl_CGSRegisterNotifyProc, CGSRegisterNotifyProc)
static struct cl_dmode *cl_dm_id(struct cl_disp *D, long id) { int i; for (i = 0; i < D->ndm; i++) if (D->dm[i].id == id) return &D->dm[i]; return 0; }
static long cl_CGSGetDisplayModeDescriptionOfLength(long disp, long i, long *d, long len)
{
    long r = CGSGetDisplayModeDescriptionOfLength(disp, i, d, len);
    if (r == 0 && len >= 0x28) {
        struct cl_disp *D = cl_disp_for(disp); struct cl_dmode *m = cl_dm_id(D, d[0]);
        if (!m && D->ndm < 256) m = &D->dm[D->ndm++];
        if (m) { m->id = d[0]; m->w = d[2]; m->h = d[3]; m->bpp = d[6]; m->hz = d[9]; }
    }
    return r;
}
DYLD_INTERPOSE(cl_CGSGetDisplayModeDescriptionOfLength, CGSGetDisplayModeDescriptionOfLength)
static long cl_CGSGetCurrentDisplayMode(long disp, long *mode)
{
    long r = CGSGetCurrentDisplayMode(disp, mode);
    struct cl_disp *D = cl_disp_for(disp);
    if (r == 0 && mode && D->vdepth) {
        if (*mode == D->vreal) *mode = D->vmode;
        else if (!cl_vbusy) { fprintf(stderr, "[gfx] display %lx was changed from outside: Mac OS 9 follows\n", disp); D->vdepth = 0; }
    }
    return r;
}
DYLD_INTERPOSE(cl_CGSGetCurrentDisplayMode, CGSGetCurrentDisplayMode)
static long cl_CGSConfigureDisplayMode(void *cfg, long disp, long mode)
{
    struct cl_disp *D = cl_disp_for(disp); struct cl_dmode *m = cl_dm_id(D, mode); long cur = -1, real = 0, r; int i;
    if (!cl_vd_on() || !m || CGSGetCurrentDisplayMode(disp, &cur)) { cl_vcfgreal = 1; return CGSConfigureDisplayMode(cfg, disp, mode); }
    if (m->bpp == 32) real = mode;
    else {
        for (i = 0; i < D->ndm && !real; i++) if (D->dm[i].id == cur && D->dm[i].bpp == 32 && D->dm[i].w == m->w && D->dm[i].h == m->h) real = cur;
        for (i = 0; i < D->ndm && !real; i++) if (D->dm[i].bpp == 32 && D->dm[i].w == m->w && D->dm[i].h == m->h && D->dm[i].hz == m->hz) real = D->dm[i].id;
        for (i = 0; i < D->ndm && !real; i++) if (D->dm[i].bpp == 32 && D->dm[i].w == m->w && D->dm[i].h == m->h) real = D->dm[i].id;
        if (!real) { cl_vcfgreal = 1; return CGSConfigureDisplayMode(cfg, disp, mode); }
    }
    D->vpend = 1; D->vnew = *m; D->vnewreal = real;
    fprintf(stderr, "[gfx] Mac OS 9 asks for display %lx: %ldx%ld, %ld bits (mode %ld): real mode %ld%s\n", disp, m->w, m->h, m->bpp, mode, real, real == cur ? ", already on" : "");
    if (real == cur) { D->vnoop = 1; return 0; }
    r = CGSConfigureDisplayMode(cfg, disp, real); if (r == 0) cl_vcfgreal = 1; else D->vpend = 0;
    return r;
}
DYLD_INTERPOSE(cl_CGSConfigureDisplayMode, CGSConfigureDisplayMode)
static long cl_CGSConfigureDisplayOrigin(void *cfg, long disp, long x, long y) { cl_vcfgreal = 1; return CGSConfigureDisplayOrigin(cfg, disp, x, y); }
DYLD_INTERPOSE(cl_CGSConfigureDisplayOrigin, CGSConfigureDisplayOrigin)
static void *cl_notify_thread(void *arg)   /* nothing changed for the window server, so tell TBE ourselves */
{ int i; usleep(20000); for (i = 0; i < 2; i++) { if (cl_np[i]) cl_np[i](100 + i, 0, 0, cl_npa[i]); usleep(20000); } return 0; }
static pthread_mutex_t cl_flm = PTHREAD_MUTEX_INITIALIZER;
static void cl_fb_clear(struct cl_disp *D, int depth);
static long cl_CGSCompleteDisplayConfiguration(void *cfg)
{
    long r; int i, vn = 0, noop; struct { int d; long m, r, w; } o[CL_NDISP];
    for (i = 0; i < CL_NDISP; i++) if (cl_disps[i].vnoop) vn = 1;
    noop = vn && !cl_vcfgreal; cl_vbusy = 1;
    pthread_mutex_lock(&cl_flm);
    for (i = 0; i < CL_NDISP; i++) {
        struct cl_disp *D = &cl_disps[i]; o[i].d = D->vdepth; o[i].m = D->vmode; o[i].r = D->vreal; o[i].w = D->vw;
        if (!D->vpend) continue;
        D->vmode = D->vnew.id; D->vreal = D->vnewreal; D->vw = D->vnew.w; D->vdepth = D->vnew.bpp == 32 ? 0 : D->vnew.bpp / 8;
        cl_fb_clear(D, D->vnew.bpp / 8);
    }
    pthread_mutex_unlock(&cl_flm);
    r = noop ? CGSCancelDisplayConfiguration(cfg) : CGSCompleteDisplayConfiguration(cfg);
    for (i = 0; i < CL_NDISP; i++) {
        struct cl_disp *D = &cl_disps[i];
        if (r && !noop && D->vpend) { D->vdepth = o[i].d; D->vmode = o[i].m; D->vreal = o[i].r; D->vw = o[i].w; }
        D->vpend = D->vnoop = 0;
    }
    if (noop) { pthread_t t; r = 0; if (pthread_create(&t, 0, cl_notify_thread, 0) == 0) pthread_detach(t); }
    cl_vcfgreal = cl_vbusy = 0;
    return r;
}
DYLD_INTERPOSE(cl_CGSCompleteDisplayConfiguration, CGSCompleteDisplayConfiguration)
static long cl_CGSCancelDisplayConfiguration(void *cfg) { int i; for (i = 0; i < CL_NDISP; i++) cl_disps[i].vpend = cl_disps[i].vnoop = 0; cl_vcfgreal = 0; return CGSCancelDisplayConfiguration(cfg); }
DYLD_INTERPOSE(cl_CGSCancelDisplayConfiguration, CGSCancelDisplayConfiguration)
static long cl_CGSGetDisplayPixelEncoding(long disp, char *out)
{
    long r = CGSGetDisplayPixelEncoding(disp, out);
    int v = cl_disp_for(disp)->vdepth;
    if (r == 0 && out && v) strcpy(out, v == 1 ? "PPPPPPPP" : "-RRRRRGGGGGBBBBB");
    return r;
}
DYLD_INTERPOSE(cl_CGSGetDisplayPixelEncoding, CGSGetDisplayPixelEncoding)
static size_t cl_CGDisplayBitsPerPixel(CGDirectDisplayID d) { int v = cl_disp_for((long)d)->vdepth; return v ? v * 8 : CGDisplayBitsPerPixel(d); }
DYLD_INTERPOSE(cl_CGDisplayBitsPerPixel, CGDisplayBitsPerPixel)
static boolean_t cl_CGDisplayCanSetPalette(CGDirectDisplayID d) { int v = cl_disp_for((long)d)->vdepth; return v ? v == 1 : CGDisplayCanSetPalette(d); }
DYLD_INTERPOSE(cl_CGDisplayCanSetPalette, CGDisplayCanSetPalette)
static CGDirectPaletteRef cl_CGPaletteCreateWithDisplay(CGDirectDisplayID d) { return cl_disp_for((long)d)->vdepth ? CGPaletteCreateDefaultColorPalette() : CGPaletteCreateWithDisplay(d); }
DYLD_INTERPOSE(cl_CGPaletteCreateWithDisplay, CGPaletteCreateWithDisplay)
static UInt32 cl_c8(float f) { return f <= 0 ? 0 : f >= 1 ? 255 : (UInt32)(f * 255 + 0.5f); }
static long cl_CGSSetDisplayPalette(long disp, void *pal)
{
    int i, ch = 0; struct cl_disp *D = cl_disp_for(disp);
    if (pal) for (i = 0; i < 256; i++) {
        CGDeviceColor c = CGSPaletteGetColorAtIndex(pal, i); UInt32 v = cl_c8(c.red) << 16 | cl_c8(c.green) << 8 | cl_c8(c.blue);
        if (v != D->lut[i]) { D->lut[i] = v; ch = 1; }
    }
    if (ch && D->vdepth == 1) D->lut_dirty = 1;      /* the refresh thread redraws: programs animate palettes */
    return D->vdepth || (cl_vd_on() && CGDisplayBitsPerPixel((CGDirectDisplayID)disp) != 8) ? 0 : CGSSetDisplayPalette(disp, pal);
}
DYLD_INTERPOSE(cl_CGSSetDisplayPalette, CGSSetDisplayPalette)
static void *cl_fb_base_ext(void) { return cl_disp_for((long)CGMainDisplayID())->base; }
static int cl_lut_dirty_ext(void) { int i, d = 0; for (i = 0; i < CL_NDISP; i++) if (cl_disps[i].lut_dirty) { d = 1; cl_disps[i].lut_dirty = 0; } return d; }
static void cl_fb_clear(struct cl_disp *D, int depth) { D->depth = 0; /* no flush until TBE has asked for the new one */ if (D->base && D->size) memset(D->base, depth == 1 ? 0 : 0xff, D->size); }   /* white */
struct cl_wctx { long wid; CGContextRef ctx; };
static struct cl_wctx cl_wctx[64];
static CGContextRef cl_window_ctx(long cid, long wid)
{
    int i, fr = -1;
    for (i = 0; i < 64; i++) { if (cl_wctx[i].wid == wid && cl_wctx[i].ctx) return cl_wctx[i].ctx; if (fr < 0 && !cl_wctx[i].ctx) fr = i; }
    if (fr < 0) { fr = 0; CGContextRelease(cl_wctx[0].ctx); cl_wctx[0].ctx = 0; }
    cl_wctx[fr].ctx = CGWindowContextCreate(cid, wid, 0); cl_wctx[fr].wid = wid;
    return cl_wctx[fr].ctx;
}
static int cl_is_105(void);
/* "Overlay" windows: TBE windows above the Dock's full-screen layer (level >= 20, i.e. the Mac OS 9 menu bar,
   which TBE reshapes to show pull-down menus). On 10.5, shrinking such a window exposes the Dock's retained layer,
   which keeps the stale pixels. So keep overlay windows full-screen and non-opaque, and paint only inside the
   shape TBE asked for (the "logical" shape), transparent elsewhere. */
struct cl_ovl { long wid; int level, nrects, active; CGRect rects[64]; };
static struct cl_ovl cl_ovl[8];
static struct cl_ovl *cl_ovl_find(long wid, int create)
{
    int i; for (i = 0; i < 8; i++) if (cl_ovl[i].wid == wid && cl_ovl[i].level) return &cl_ovl[i];
    if (!create) return 0;
    for (i = 0; i < 8; i++) if (!cl_ovl[i].level) { memset(&cl_ovl[i], 0, sizeof cl_ovl[i]); cl_ovl[i].wid = wid; return &cl_ovl[i]; }
    return 0;
}
static int cl_own_flush_locked(long cid, CGRect dirty);
static int cl_own_flush(long cid, CGRect dirty)
{ int k; pthread_mutex_lock(&cl_flm); k = cl_own_flush_locked(cid, dirty); pthread_mutex_unlock(&cl_flm); return k; }
static int cl_own_flush_locked(long cid, CGRect dirty)
{
    long wids[64], n = 0, i; CGColorSpaceRef cs; int drew = 0, di; static UInt32 *conv; static size_t convn;
    CGRect db[CL_NDISP]; int ddep[CL_NDISP], any = 0;
    for (di = 0; di < CL_NDISP; di++) {   /* the displays Mac OS 9 has a framebuffer for, and where they are */
        struct cl_disp *D = &cl_disps[di]; int dep = D->depth == 4 ? 4 : D->depth == 3 ? 2 : D->depth == 2 || D->depth == 1 ? 1 : 0;
        ddep[di] = 0;
        if (!D->used || !D->base || D->rowbytes <= 0 || !dep || (D->vdepth && dep != D->vdepth) || !CGDisplayIsActive((CGDirectDisplayID)D->id)) continue;
        db[di] = CGDisplayBounds((CGDirectDisplayID)D->id);
        if (db[di].size.width * dep > D->rowbytes) db[di].size.width = D->rowbytes / dep;
        if (D->size && db[di].size.height * D->rowbytes > D->size) db[di].size.height = D->size / D->rowbytes;
        if (!CGRectIsEmpty(db[di])) { ddep[di] = dep; any = 1; }
    }
    if (!any) return 0;
    { long e = CGSGetWindowList(cid, cid, 64, wids, &n); static int dn; static long lastn = -1;
      if (cfg_get("CLASSICUS_GFX_LOG") && n != lastn && dn++ < 40) { int q; lastn = n; fprintf(stderr, "[gfx] onscreen list(%lx) = %ld n=%ld:", cid, e, n); for (q = 0; q < n && q < 10; q++) fprintf(stderr, " %lx", wids[q]); fprintf(stderr, "\n"); }
      if (e != 0) return 0; }
    cs = CGColorSpaceCreateDeviceRGB();
    for (i = 0; i < n; i++) for (di = 0; di < CL_NDISP; di++) if (ddep[di]) {   /* a window can lie across two displays */
        struct cl_disp *D = &cl_disps[di]; int dep = ddep[di];
        CGRect wr, in; CGContextRef ctx; CGDataProviderRef dp; CGImageRef im; size_t x0, y0, w, h;
        if (CGSGetWindowBounds(cid, wids[i], &wr) != 0) continue;
        /* never draw into windows that are not on screen: on 10.5 their flushed bits reach the screen anyway and
           stay behind in retained layers (the Dock's full-screen window); they are repainted when ordered in */
        { unsigned char oi = 0; if (CGSWindowIsOrderedIn(cid, wids[i], &oi) == 0 && !oi) continue; }
        in = CGRectIntegral(CGRectIntersection(wr, dirty));
        /* stay inside the framebuffer: windows parked off screen (e.g. at 16384,16384) must not read past it */
        if (!CGRectIsEmpty(in)) in = CGRectIntersection(in, db[di]);
        if (CGRectIsEmpty(in)) continue;
        x0 = (size_t)(in.origin.x - db[di].origin.x); y0 = (size_t)(in.origin.y - db[di].origin.y); w = (size_t)in.size.width; h = (size_t)in.size.height;
        if (!w || !h) continue;
        if (!(ctx = cl_window_ctx(cid, wids[i]))) continue;
        if (dep == 4) {
            dp = CGDataProviderCreateWithData(0, (char *)D->base + y0 * D->rowbytes + x0 * 4, (h - 1) * D->rowbytes + w * 4, 0);
            im = CGImageCreate(w, h, 8, 32, D->rowbytes, cs, kCGImageAlphaNoneSkipFirst, dp, 0, false, kCGRenderingIntentDefault);
        } else {   /* 256 or thousands of colours: convert */
            size_t y, x; if (convn < w * h) { free(conv); convn = w * h; conv = malloc(convn * 4); if (!conv) { convn = 0; continue; } }
            for (y = 0; y < h; y++) {
                const unsigned char *src = (const unsigned char *)D->base + (y0 + y) * D->rowbytes + x0 * dep; UInt32 *q = conv + y * w;
                if (dep == 1) for (x = 0; x < w; x++) q[x] = D->lut[src[x]];
                else { const UInt16 *s2 = (const UInt16 *)src; for (x = 0; x < w; x++) { UInt32 v = s2[x], R = v >> 10 & 31, G = v >> 5 & 31, B = v & 31; q[x] = (R << 3 | R >> 2) << 16 | (G << 3 | G >> 2) << 8 | (B << 3 | B >> 2); } }
            }
            dp = CGDataProviderCreateWithData(0, conv, w * h * 4, 0);
            im = CGImageCreate(w, h, 8, 32, w * 4, cs, kCGImageAlphaNoneSkipFirst, dp, 0, false, kCGRenderingIntentDefault);
        }
        CGContextSaveGState(ctx);
        CGContextSetBlendMode(ctx, (CGBlendMode)17 /* kCGBlendModeCopy, 10.5 */);
        CGContextSetInterpolationQuality(ctx, kCGInterpolationNone);
        { struct cl_ovl *o = cl_ovl_find(wids[i], 0);
          CGRect dst = CGRectMake(in.origin.x - wr.origin.x, wr.size.height - (in.origin.y - wr.origin.y) - h, w, h);
          if (o && o->active) {
              int k; CGRect cr[64]; int nc = 0;
              CGContextClearRect(ctx, dst);
              for (k = 0; k < o->nrects && nc < 64; k++) {
                  CGRect g = CGRectIntersection(o->rects[k], in);
                  if (CGRectIsEmpty(g)) continue;
                  cr[nc++] = CGRectMake(g.origin.x - wr.origin.x, wr.size.height - (g.origin.y - wr.origin.y) - g.size.height, g.size.width, g.size.height);
              }
              if (nc) { CGContextClipToRects(ctx, cr, nc); CGContextDrawImage(ctx, dst, im); }
          } else CGContextDrawImage(ctx, dst, im); }
        CGContextRestoreGState(ctx);
        CGContextFlush(ctx);
        CGImageRelease(im); CGDataProviderRelease(dp); drew++;
    }
    CGColorSpaceRelease(cs);
    return drew;
}
static long cl_CGSFlushClassicShape(long a,long b,long c,long d,long e,long f,long g,long h)
{
    static int own = -1; long reg = 0; CGRect r;
    if (own < 0) { const char *v = cfg_get("CLASSICUS_OWN_FLUSH"); own = v ? atoi(v) : cl_leopard_gfx; }
    if (!own) return CGSFlushClassicShape(a,b,c,d,e,f,g,h);
    if (b && CGSBoundingShapeGetRegion(b, &reg) == 0 && reg) {
        if (CGSGetRegionBounds(reg, &r) == 0) {
            int k = cl_own_flush(a, r);
            static int n; if (cfg_get("CLASSICUS_GFX_LOG") && n++ < 30) fprintf(stderr, "[gfx] own flush %d,%d %dx%d -> %d window(s)\n", (int)r.origin.x, (int)r.origin.y, (int)r.size.width, (int)r.size.height, k);
        }
        CGSReleaseRegion(reg);
    }
    return 0;
}
DYLD_INTERPOSE(cl_CGSFlushClassicShape, CGSFlushClassicShape)
CL_LOGWRAP(CGSFillClassicBuffer, 20)
/* 10.5: hardware fills/copies go straight to the screen (into the topmost retained window, e.g. the Dock's
   full-screen layer), not into Classic's buffer. Report no acceleration so Mac OS 9 draws in software. */
extern long CGSDisplayCanHWFill(long,long,long,long,long,long,long,long);
static long cl_CGSDisplayCanHWFill(long a,long b,long c,long d,long e,long f,long g,long h)
{ long r = CGSDisplayCanHWFill(a,b,c,d,e,f,g,h); if (cfg_get("CLASSICUS_GFX_LOG")) fprintf(stderr, "[gfx] CGSDisplayCanHWFill = %ld%s\n", r, cl_leopard_gfx ? " (refused)" : ""); return cl_leopard_gfx ? 0 : r; }
DYLD_INTERPOSE(cl_CGSDisplayCanHWFill, CGSDisplayCanHWFill)
extern long CGSDisplayCanHWCopy(long,long,long,long,long,long,long,long);
static long cl_CGSDisplayCanHWCopy(long a,long b,long c,long d,long e,long f,long g,long h)
{ long r = CGSDisplayCanHWCopy(a,b,c,d,e,f,g,h); if (cfg_get("CLASSICUS_GFX_LOG")) fprintf(stderr, "[gfx] CGSDisplayCanHWCopy = %ld%s\n", r, cl_leopard_gfx ? " (refused)" : ""); return cl_leopard_gfx ? 0 : r; }
DYLD_INTERPOSE(cl_CGSDisplayCanHWCopy, CGSDisplayCanHWCopy)
/* TBE tags every window with bits 0x2 and 0x40000 (tag words at *c, c[1]; count d). */
extern long CGSSetWindowTags(long,long,long,long,long,long,long,long);
static long cl_CGSSetWindowTags(long a,long b,long c,long d,long e,long f,long g,long h)
{
    long r; UInt32 save[2] = {0, 0}; const char *v = cfg_get("CLASSICUS_TAG_DROP"); UInt32 drop = v ? strtoul(v, 0, 16) : (cl_is_105() ? 0x40000 : 0);   /* 10.5: this tag makes window changes leave stale pixels in the Dock layer. 0x2 = fade out during Expose */
    if (c) { save[0] = ((UInt32 *)c)[0]; save[1] = ((UInt32 *)c)[1]; ((UInt32 *)c)[0] &= ~drop;
             /* 10.5 draws a drop shadow around every window; 10.4 draws none around Classic's windows.
                Add the no-shadow tag (0x8) to each Classic window (CLASSICUS_WINDOW_SHADOWS=1 keeps the shadows). */
             { const char *ws = cfg_get("CLASSICUS_WINDOW_SHADOWS"); if (cl_is_105() && !(ws && atoi(ws))) ((UInt32 *)c)[0] |= 0x8; } }
    r = (c && !((UInt32 *)c)[0] && !((UInt32 *)c)[1]) ? 0 : CGSSetWindowTags(a,b,c,d,e,f,g,h);
    if (cfg_get("CLASSICUS_GFX_LOG")) fprintf(stderr, "[gfx] CGSSetWindowTags(%lx, %lx, %08lx %08lx, %ld) drop %lx = %ld\n", a, b, (unsigned long)save[0], (unsigned long)save[1], d, (unsigned long)drop, r);
    if (c) { ((UInt32 *)c)[0] = save[0]; }
    return r;
}
DYLD_INTERPOSE(cl_CGSSetWindowTags, CGSSetWindowTags)
/* CGBlt_copyBytes(widthBytes, height, src, dst, srcRowBytes, dstRowBytes): QuickDraw's blits into the screen go
   through here. Log its result on 10.5 and do the copy ourselves (CLASSICUS_OWN_BLT=1, default on 10.5). */
extern long CGBlt_copyBytes(long,long,long,long,long,long,long,long);
static long cl_CGBlt_copyBytes(long a,long b,long c,long d,long e,long f,long g,long h)
{
    static int own = -1; static int n;
    if (own < 0) { const char *v = cfg_get("CLASSICUS_OWN_BLT"); own = v ? atoi(v) : cl_is_105(); }
    if (cfg_get("CLASSICUS_GFX_LOG") && n++ < 20) fprintf(stderr, "[gfx] CGBlt_copyBytes(w %ld, h %ld, src %lx, dst %lx, srb %ld, drb %ld)\n", a, b, c, d, e, f);
    if (own && a > 0 && b > 0 && c && d && e >= a && f >= a && a <= 65536 && b <= 8192) {
        long y;
        if ((unsigned long)d > (unsigned long)c) { for (y = b - 1; y >= 0; y--) memmove((char *)d + y * f, (const char *)c + y * e, (size_t)a); }
        else for (y = 0; y < b; y++) memmove((char *)d + y * f, (const char *)c + y * e, (size_t)a);
        return 0;
    }
    { static int rn; if (rn++ < 40) fprintf(stderr, "[gfx] CGBlt_copyBytes not handled: (w %ld, h %ld, src %lx, dst %lx, srb %ld, drb %ld, %lx, %lx)\n", a, b, c, d, e, f, g, h); }
    return CGBlt_copyBytes(a,b,c,d,e,f,g,h);
}
DYLD_INTERPOSE(cl_CGBlt_copyBytes, CGBlt_copyBytes)
CL_LOGWRAP(CGSDisplayHWFill, 20)
CL_LOGWRAP(CGSDisplayHWCopy, 20)
CL_LOGWRAP(CGSDisplayHWSync, 5)
extern long CGSGetDisplayBaseAddress(long,long,long,long,long,long,long,long);
static long cl_CGSGetDisplayBaseAddress(long a,long b,long c,long d,long e,long f,long g,long h)
{
    long r = CGSGetDisplayBaseAddress(a,b,c,d,e,f,g,h);
    /* On 10.5 the address is the real (composited) framebuffer: Mac OS 9 drawing there lands on screen under and
       over other windows. Give it a private shadow buffer instead; our own flush copies it into TBE's windows. */
    if (r == 0 && b && *(void **)b) {
        static int use = -1; struct cl_disp *D = cl_disp_for(a);
        if (use < 0) { const char *v = cfg_get("CLASSICUS_SHADOW_FB"); use = v ? atoi(v) : cl_is_105(); }
        if (use) {
            CGDirectDisplayID disp = (CGDirectDisplayID)a; size_t now = CGDisplayBytesPerRow(disp) * CGDisplayPixelsHigh(disp);
            if (!D->shadow || now > D->size) {   /* (or a display came back with more pixels than any mode it had) */
                size_t sz = CGDisplayBytesPerRow(disp) * (CGDisplayPixelsHigh(disp) + 64); int mi;
                for (mi = 0; mi < D->ndm; mi++) { size_t z = ((D->dm[mi].w * 4 + 255) & ~255) * (D->dm[mi].h + 64); if (z > sz) sz = z; }   /* the resolution can grow later */
                vm_address_t va = 0; const char *sa = disp == CGMainDisplayID() ? cfg_get("CLASSICUS_SHADOW_ADDR") : 0; kern_return_t kr = KERN_FAILURE;
                if (sa) { va = strtoul(sa, 0, 16); kr = vm_allocate(mach_task_self(), &va, round_page(sz), VM_FLAGS_FIXED); if (kr) va = 0; }
                if (kr == KERN_SUCCESS || vm_allocate(mach_task_self(), &va, round_page(sz), VM_FLAGS_ANYWHERE) == KERN_SUCCESS) {
                    memcpy((void *)va, *(void **)b, now);
                    pthread_mutex_lock(&cl_flm); D->shadow = (void *)va; D->size = round_page(sz); D->base = D->shadow; pthread_mutex_unlock(&cl_flm);
                    fprintf(stderr, "[gfx] display %lx: shadow framebuffer %p (%lu bytes) replaces %p\n", a, D->shadow, (unsigned long)sz, *(void **)b);
                }
            }
            if (D->shadow) *(void **)b = D->shadow;
        }
        D->base = *(void **)b;
    }
    if (cfg_get("CLASSICUS_GFX_LOG")) fprintf(stderr, "[gfx] CGSGetDisplayBaseAddress(%lx) = %ld -> %p\n", a, r, b ? *(void **)b : 0);
    return r;
}
DYLD_INTERPOSE(cl_CGSGetDisplayBaseAddress, CGSGetDisplayBaseAddress)
extern long CGSGetDisplayRowBytes(long,long,long,long,long,long,long,long);
static long cl_CGSGetDisplayRowBytes(long a,long b,long c,long d,long e,long f,long g,long h)
{
    long r = CGSGetDisplayRowBytes(a,b,c,d,e,f,g,h);
    struct cl_disp *D = cl_disp_for(a);
    if (r == 0 && b && D->vdepth) *(long *)b = (D->vw * D->vdepth + 31) & ~31;
    if (r == 0 && b) D->rowbytes = *(long *)b;
    if (cfg_get("CLASSICUS_GFX_LOG")) fprintf(stderr, "[gfx] CGSGetDisplayRowBytes(%lx) = %ld -> %ld\n", a, r, b ? *(long *)b : 0);
    return r;
}
DYLD_INTERPOSE(cl_CGSGetDisplayRowBytes, CGSGetDisplayRowBytes)
extern long CGSGetDisplayDepth(long,long,long,long,long,long,long,long);
static long cl_CGSGetDisplayDepth(long a,long b,long c,long d,long e,long f,long g,long h)
{
    long r = CGSGetDisplayDepth(a,b,c,d,e,f,g,h);
    struct cl_disp *D = cl_disp_for(a);
    if (r == 0 && b && D->vdepth) *(long *)b = D->vdepth == 1 ? 2 : 3;   /* a code: 1 = 8 bits grey, 2 = 8 bits colour, 3 = 16, 4 = 32 */
    if (r == 0 && b) D->depth = *(long *)b;
    if (cfg_get("CLASSICUS_GFX_LOG")) fprintf(stderr, "[gfx] CGSGetDisplayDepth(%lx) = %ld -> %ld\n", a, r, b ? *(long *)b : 0);
    return r;
}
DYLD_INTERPOSE(cl_CGSGetDisplayDepth, CGSGetDisplayDepth)
CL_LOGWRAP(CGSGetDisplayBounds, 10)
CL_LOGWRAP(CGSSetWindowEventMask, 20)
/* TBE asks for retained windows (backing type 0). 10.5 emulates retained windows through the screen, so when one
   shrinks or moves, its old pixels stay behind in other retained layers (the Dock's full-screen window turns
   white). With our own flush, buffered windows work, so ask for those on 10.5. */
static int cl_is_105(void) { static int v = -1; if (v < 0) { SInt32 g = 0; Gestalt(gestaltSystemVersion, &g); v = g >= 0x1050; } return v; }
extern long CGSNewWindow(long,long,long,long,long,long,long,long);
static long cl_CGSNewWindow(long a,long b,long c,long d,long e,long f,long g,long h)
{
    long r, bt = b; const char *v = cfg_get("CLASSICUS_BUFFERED_WINDOWS");
    if (b == 0 && (v ? atoi(v) : cl_is_105())) bt = 2;
    r = CGSNewWindow(a,bt,c,d,e,f,g,h);
    if (cfg_get("CLASSICUS_GFX_LOG")) fprintf(stderr, "[gfx] CGSNewWindow(%lx, type %ld->%ld, %lx, %lx, %lx) = %ld -> wid %lx\n", a, b, bt, c, d, e, r, (r == 0 && d > 0x1000) ? *(long *)d : 0);
    return r;
}
DYLD_INTERPOSE(cl_CGSNewWindow, CGSNewWindow)
CL_LOGWRAP(CGSAddSurface, 10)
CL_LOGWRAP(CGSOrderSurface, 10)
CL_LOGWRAP(CGSSetSurfaceBounds, 10)
CL_LOGWRAP(CGSShapeSurface, 10)
extern long CGSSetWindowShape(long,long,long,long,long,long,long,long);
/* windows we ordered out because TBE gave them an empty shape */
static long cl_hidden[64]; static int cl_nhidden;
static int cl_hidden_remove(long wid) { int k; for (k = 0; k < cl_nhidden; k++) if (cl_hidden[k] == wid) { cl_hidden[k] = cl_hidden[--cl_nhidden]; return 1; } return 0; }
static void cl_hidden_add(long wid) { if (cl_nhidden < 64) cl_hidden[cl_nhidden++] = wid; }
extern long CGSWindowIsOrderedIn(long cid, long wid, unsigned char *out);
static int CGSWindowIsOrderedIn_(long cid, long wid) { unsigned char v = 1; if (CGSWindowIsOrderedIn(cid, wid, &v) != 0) return 1; return v != 0; }
extern long CGSRegionEnumerator(long region);
extern CGRect *CGSNextRect(long en);
extern long CGSReleaseRegionEnumerator(long en);
extern long CGSSetWindowOpacity(long cid, long wid, long opaque);
extern long CGSNewRegionWithRect(const CGRect *r, long *out);
static long cl_CGSSetWindowShape(long a,long b,long c,long d,long e,long f,long g,long h)
{
    long r; struct cl_ovl *o = cl_leopard_gfx ? cl_ovl_find(b, 0) : 0;
    if (o && e) {
        /* remember the logical shape, give the window all the displays */
        long en = CGSRegionEnumerator(e); CGRect *rp; int k = 0; long full = 0; CGRect fr = cl_all_displays();   /* pop-up menus can open on any display */
        pthread_mutex_lock(&cl_flm);
        if (en) { while ((rp = CGSNextRect(en)) && k < 64) o->rects[k++] = *rp; CGSReleaseRegionEnumerator(en); }
        o->nrects = k;
        pthread_mutex_unlock(&cl_flm);
        if (!o->active) { CGSSetWindowOpacity(a, b, 0); }
        if (CGSNewRegionWithRect(&fr, &full) == 0 && full) { r = CGSSetWindowShape(a, b, c, d, full, f, g, h); CGSReleaseRegion(full); }
        else r = CGSSetWindowShape(a,b,c,d,e,f,g,h);
        o->active = 1;
        if (r == 0) cl_own_flush(a, fr);
        if (cfg_get("CLASSICUS_GFX_LOG")) { static int n; if (n++ < 40) fprintf(stderr, "[gfx] overlay %lx: logical shape %d rect(s), physical full screen = %ld\n", b, k, r); }
        return r;
    }
    r = CGSSetWindowShape(a,b,c,d,e,f,g,h);   /* (cid, wid, float x, float y, region): floats in f1/f2, region in r7 */
    /* TBE hides windows it keeps for reuse by giving them an empty shape; 10.5 keeps showing the old shape.
       Order such windows out, and back in when they get a real shape again. */
    if (r == 0 && cl_leopard_gfx && e && cfg_get("CLASSICUS_EMPTY_SHAPE_HIDE") && atoi(cfg_get("CLASSICUS_EMPTY_SHAPE_HIDE"))) {
        CGRect rb = CGRectZero; int was;
        CGSGetRegionBounds(e, &rb);
        was = cl_hidden_remove(b);
        if (CGRectIsEmpty(rb)) {
            if (CGSWindowIsOrderedIn_(a, b)) { CGSOrderWindow(a, b, 0, 0, 0, 0, 0, 0); cl_hidden_add(b); }
            else if (was) cl_hidden_add(b);
        } else if (was) {
            CGSOrderWindow(a, b, 1, 0, 0, 0, 0, 0);
            if (CGSGetWindowBounds(a, b, &rb) == 0) cl_own_flush(a, rb);
        }
    }
    if (r == 0 && cl_leopard_gfx) { CGRect wr; if (CGSGetWindowBounds(a, b, &wr) == 0) cl_own_flush(a, wr); }
    if (cfg_get("CLASSICUS_GFX_LOG")) { static int n; CGRect rb = CGRectZero; if (e) CGSGetRegionBounds(e, &rb);
        if (n++ < 60) fprintf(stderr, "[gfx] CGSSetWindowShape(%lx, %lx, region %d,%d %dx%d) = %ld\n", a, b, (int)rb.origin.x, (int)rb.origin.y, (int)rb.size.width, (int)rb.size.height, r); }
    return r;
}
DYLD_INTERPOSE(cl_CGSSetWindowShape, CGSSetWindowShape)
/* ---- Visible regions. Mac OS 9 clips each window's drawing to the visible region TBE gets from the window server
   (CGSLockWindowVisibleRegion), notices changes through CGSWindowVisibleRegionSeed and redraws what
   CGSGetWindowDirtyRegion reports as newly exposed. With 10.5's compositing every window is "fully visible" and
   nothing is ever exposed, so Mac OS 9 windows drew over each other and never repainted after being uncovered.
   Compute them ourselves: a window's bounds minus the TBE windows in front of it (other applications' windows do
   not matter: each Classic window has its own backing now). ---- */
extern long CGSLockWindowVisibleRegion(long,long,long,long,long,long,long,long);
extern long CGSUnlockWindowVisibleRegion(long,long,long,long,long,long,long,long);
extern long CGSWindowVisibleRegionSeed(long,long,long,long,long,long,long,long);
extern long CGSGetWindowDirtyRegion(long,long,long,long,long,long,long,long);
extern long CGSClearWindowDirtyRegion(long,long,long,long,long,long,long,long);
extern long CGSNewEmptyRegion(long *out);
extern long CGSDiffRegion(long a, long b, long *out);
extern long CGSUnionRegion(long a, long b, long *out);
extern long CGSCopyRegion(long a, long *out);
extern int CGSRegionsEqual(long a, long b);
extern int CGSRegionIsEmpty(long a);
static int cl_fake_locks(void) { static int v = -1; if (v < 0) { const char *s = cfg_get("CLASSICUS_FAKE_VISLOCK"); v = s ? atoi(s) : cl_is_105(); } return v; }
struct cl_vis { long wid, vis, exposed; long seed; };
static struct cl_vis cl_vis[64]; static pthread_mutex_t cl_vm = PTHREAD_MUTEX_INITIALIZER;
static struct cl_vis *cl_vis_for(long wid)
{
    int i, fr = -1;
    for (i = 0; i < 64; i++) { if (cl_vis[i].wid == wid) return &cl_vis[i]; if (fr < 0 && !cl_vis[i].wid) fr = i; }
    if (fr < 0) fr = 0;
    if (cl_vis[fr].vis) CGSReleaseRegion(cl_vis[fr].vis);
    if (cl_vis[fr].exposed) CGSReleaseRegion(cl_vis[fr].exposed);
    cl_vis[fr].wid = wid; CGSNewEmptyRegion(&cl_vis[fr].vis); CGSNewEmptyRegion(&cl_vis[fr].exposed); cl_vis[fr].seed = 1;
    return &cl_vis[fr];
}
static long cl_compute_vis(long cid, long wid)
{
    long wids[64], n = 0, i, rg = 0; CGRect wr;
    if (CGSGetOnScreenWindowList(cid, cid, 64, wids, &n) != 0 || CGSGetWindowBounds(cid, wid, &wr) != 0) { CGSNewEmptyRegion(&rg); return rg; }
    for (i = 0; i < n && wids[i] != wid; i++) ;
    if (i == n) { CGSNewEmptyRegion(&rg); return rg; }          /* not on screen */
    CGSNewRegionWithRect(&wr, &rg);
    while (--i >= 0) {                                             /* windows in front of it */
        CGRect fr; long fg = 0, out = 0;
        if (CGSGetWindowBounds(cid, wids[i], &fr) != 0 || CGRectIsEmpty(fr) || !CGRectIntersectsRect(fr, wr)) continue;
        if (CGSNewRegionWithRect(&fr, &fg) == 0 && CGSDiffRegion(rg, fg, &out) == 0) { CGSReleaseRegion(rg); rg = out; }
        if (fg) CGSReleaseRegion(fg);
    }
    return rg;
}
static struct cl_vis *cl_vis_update(long cid, long wid)
{
    struct cl_vis *v = cl_vis_for(wid); long nv = cl_compute_vis(cid, wid);
    if (!CGSRegionsEqual(nv, v->vis)) {
        long gained = 0, ex = 0;
        if (CGSDiffRegion(nv, v->vis, &gained) == 0) {
            if (CGSUnionRegion(v->exposed, gained, &ex) == 0) { CGSReleaseRegion(v->exposed); v->exposed = ex; }
            CGSReleaseRegion(gained);
        }
        CGSReleaseRegion(v->vis); v->vis = nv; v->seed++;
    } else CGSReleaseRegion(nv);
    return v;
}
static long cl_CGSLockWindowVisibleRegion(long a,long b,long c,long d,long e,long f,long g,long h)
{
    if (cl_fake_locks() && c) {
        static struct { long wid, rg; } held[32]; static int nh; int i; long rg = 0; struct cl_vis *v;
        pthread_mutex_lock(&cl_vm);
        v = cl_vis_update(a, b); CGSCopyRegion(v->vis, &rg);
        for (i = 0; i < nh && held[i].wid != b; i++) ;
        if (i < nh) CGSReleaseRegion(held[i].rg); else if (nh < 32) nh++; else i = 0;
        held[i].wid = b; held[i].rg = rg;     /* released at the window's next lock */
        pthread_mutex_unlock(&cl_vm);
        *(long *)c = rg; return 0;
    }
    return CGSLockWindowVisibleRegion(a,b,c,d,e,f,g,h);
}
DYLD_INTERPOSE(cl_CGSLockWindowVisibleRegion, CGSLockWindowVisibleRegion)
static long cl_CGSUnlockWindowVisibleRegion(long a,long b,long c,long d,long e,long f,long g,long h)
{
    if (cl_fake_locks()) return 0;
    return CGSUnlockWindowVisibleRegion(a,b,c,d,e,f,g,h);
}
DYLD_INTERPOSE(cl_CGSUnlockWindowVisibleRegion, CGSUnlockWindowVisibleRegion)
static long cl_CGSWindowVisibleRegionSeed(long a,long b,long c,long d,long e,long f,long g,long h)
{
    if (cl_fake_locks() && c) { struct cl_vis *v; pthread_mutex_lock(&cl_vm); v = cl_vis_update(a, b); *(long *)c = v->seed; pthread_mutex_unlock(&cl_vm); return 0; }
    return CGSWindowVisibleRegionSeed(a,b,c,d,e,f,g,h);
}
DYLD_INTERPOSE(cl_CGSWindowVisibleRegionSeed, CGSWindowVisibleRegionSeed)
static long cl_CGSGetWindowDirtyRegion(long a,long b,long c,long d,long e,long f,long g,long h)
{
    if (cl_fake_locks() && c) {
        struct cl_vis *v; long rg = 0;
        pthread_mutex_lock(&cl_vm); v = cl_vis_update(a, b); CGSCopyRegion(v->exposed, &rg); pthread_mutex_unlock(&cl_vm);
        *(long *)c = rg;
        { static int n; if (cfg_get("CLASSICUS_GFX_LOG") && !CGSRegionIsEmpty(rg) && n++ < 40) { CGRect r; CGSGetRegionBounds(rg, &r); fprintf(stderr, "[gfx] window %lx exposed %d,%d %dx%d\n", b, (int)r.origin.x, (int)r.origin.y, (int)r.size.width, (int)r.size.height); } }
        return 0;
    }
    return CGSGetWindowDirtyRegion(a,b,c,d,e,f,g,h);
}
DYLD_INTERPOSE(cl_CGSGetWindowDirtyRegion, CGSGetWindowDirtyRegion)
static long cl_CGSClearWindowDirtyRegion(long a,long b,long c,long d,long e,long f,long g,long h)
{
    if (cl_fake_locks()) { struct cl_vis *v; pthread_mutex_lock(&cl_vm); v = cl_vis_for(b); CGSReleaseRegion(v->exposed); CGSNewEmptyRegion(&v->exposed); pthread_mutex_unlock(&cl_vm); return 0; }
    return CGSClearWindowDirtyRegion(a,b,c,d,e,f,g,h);
}
DYLD_INTERPOSE(cl_CGSClearWindowDirtyRegion, CGSClearWindowDirtyRegion)
CL_LOGWRAP(CGSSetMouseFocusWindow, 10)
extern long CGSOrderWindow(long,long,long,long,long,long,long,long);
static long cl_CGSOrderWindow(long a,long b,long c,long d,long e,long f,long g,long h)
{
    long r;
    if (cl_hidden_remove(b) && c != 0) { /* TBE orders a window we hid: keep it hidden until it gets a shape */ cl_hidden_add(b); return 0; }
    r = CGSOrderWindow(a,b,c,d,e,f,g,h);
    if (cfg_get("CLASSICUS_GFX_LOG")) { static int n; if (n++ < 30) fprintf(stderr, "[gfx] CGSOrderWindow(%lx, %lx, %ld, %lx) = %ld\n", a, b, c, d, r); }
    if (r == 0 && c != 0 && cl_leopard_gfx) {
        CGRect wr;
        /* 10.4 kept an active application's windows above other applications' windows; 10.5 doesn't for TBE */
        if (cl_front_on_tbe == 1 && cl_tbe_is_front()) cl_raise_windows();
        if (CGSGetWindowBounds(a, b, &wr) == 0) cl_own_flush(a, wr);   /* repaint on order-in */
    }
    return r;
}
DYLD_INTERPOSE(cl_CGSOrderWindow, CGSOrderWindow)
extern long CGSSetWindowLevel(long,long,long,long,long,long,long,long);
static long cl_CGSSetWindowLevel(long a,long b,long c,long d,long e,long f,long g,long h)
{
    long r = CGSSetWindowLevel(a,b,c,d,e,f,g,h);
    if (r == 0 && c == 26) {   /* Mac OS 9's menu bar window */
        const char *sv = cfg_get("CLASSICUS_MBAR_SHADOW");
        cl_mbar_wid = b;
        if (cl_is_105() && !(sv && atoi(sv))) {   /* 10.5 gives windows at this level a heavy drop shadow; 10.4's menu bar has none */
            UInt32 tags[2] = { 0x8 | 0x800, 0 };  /* no shadow; and it is on every space, as a menu bar should be */
            long tr = CGSSetWindowTags(a, b, (long)tags, 32, 0, 0, 0, 0);
            if (cfg_get("CLASSICUS_GFX_LOG")) fprintf(stderr, "[gfx] menu bar %lx: no shadow = %ld\n", b, tr);
        }
    }
    if (cfg_get("CLASSICUS_GFX_LOG")) { static int n; if (n++ < 30) fprintf(stderr, "[gfx] CGSSetWindowLevel(%lx, %lx, %ld) = %ld\n", a, b, c, r); }
    if (r == 0 && cl_leopard_gfx) {
        const char *v = cfg_get("CLASSICUS_OVERLAY"); int use = v ? atoi(v) : 0;   /* not needed since the window tags fix */
        pthread_mutex_lock(&cl_flm);
        if (use && c >= 20 && c < 1000) { struct cl_ovl *o = cl_ovl_find(b, 1); if (o) o->level = (int)c; }
        else { struct cl_ovl *o = cl_ovl_find(b, 0); if (o) o->level = 0; }
        pthread_mutex_unlock(&cl_flm);
    }
    return r;
}
DYLD_INTERPOSE(cl_CGSSetWindowLevel, CGSSetWindowLevel)
CL_LOGWRAP(CGSShowBackstopMenuBar, 10)
CL_LOGWRAP(CGSHideBackstopMenuBar, 10)
/* ---- Clipboard. TBE puts the Mac OS 9 scrap on the pasteboard as promised flavors and expects the pasteboard
   server to call its promise keeper when another application pastes. On 10.5 that callback never reaches TBE (its
   main thread runs Mac OS 9, not a run loop), so pastes time out and get nothing. Keep the clipboard's promises
   ourselves, a moment after TBE has made them; that also leaves the data there when Classic stops. ---- */
/* TBE aborts when Mac OS 9 takes an exception it can't handle (in catch_exception_raise_state_identity). Say what it was
   first: its registers r27, r26, r22 still hold the exception, its codes and the thread state. */
static void cl_abort_report(long exc, long *code, UInt32 *st) __attribute__((noinline));
static void cl_abort_report(long exc, long *code, UInt32 *st)
{
    int i; UInt32 sp, buf[3]; vm_size_t got;
    fprintf(stderr, "[abort] exception %ld code %lx %lx\n", exc, code[0], code[1]);
    fprintf(stderr, "[abort] pc %08lx msr %08lx cr %08lx lr %08lx ctr %08lx\n", (unsigned long)st[0], (unsigned long)st[1], (unsigned long)st[34], (unsigned long)st[36], (unsigned long)st[37]);
    for (i = 0; i < 32; i++) fprintf(stderr, "%s r%-2d %08lx%s", i % 8 ? "" : "[abort]", i, (unsigned long)st[2 + i], i % 8 == 7 ? "\n" : "");
    sp = st[3];
    for (i = 0; i < 24 && sp; i++) { got = 0; if (vm_read_overwrite(mach_task_self(), sp, 12, (vm_address_t)buf, &got) || got != 12) break;
        fprintf(stderr, "[abort] frame %08lx lr %08lx\n", (unsigned long)sp, (unsigned long)buf[2]); if (buf[0] <= sp) break; sp = buf[0]; }
}
static void cl_abort(void) __attribute__((noreturn));
static void cl_abort(void)
{
    long a, b, d, lr = (long)__builtin_return_address(0);
    asm volatile("mr %0,r27\n\tmr %1,r26\n\tmr %2,r22" : "=&r"(a), "=&r"(b), "=&r"(d));
    if (lr == 0x5e00ca80) cl_abort_report(a, (long *)b, (UInt32 *)d);
    else fprintf(stderr, "[abort] abort() called from %lx\n", lr);
    abort();
}
DYLD_INTERPOSE(cl_abort, abort)
typedef OSStatus (*cl_keeper_fn)(PasteboardRef, PasteboardItemID, CFStringRef, void *);
static cl_keeper_fn cl_keeper; static void *cl_keeper_ctx;
struct cl_promise { PasteboardRef pb; PasteboardItemID item; CFStringRef flavor; };
static struct cl_promise cl_promises[64]; static int cl_npromises; static pthread_mutex_t cl_pm = PTHREAD_MUTEX_INITIALIZER;
/* 10.5's CoreFoundation answers "give me the promised data" from a message port on the main run loop
   (_CFPasteboardPromiseData adds it to CFRunLoopGetMain), which TBE never runs. For drags, put that port on TBE's drag
   thread, where 10.4 has it. It must be that thread: TBE's drag code waits for Mac OS 9's answers on one port, which
   it adds to the run loop of whichever thread waits first, and its tracking handlers wait there too.
   The clipboard's promises are kept from one permanent thread of our own. */
extern int nlist(const char *, struct nlist *);
static CFMessagePortRef *cl_pb_client_port(void)
{   /* CoreFoundation's private __CFPasteboardClientPort: its distance from an exported variable of the same segment comes
       from the symbol table of the file (the shared cache in memory leaves private symbols out) */
    struct nlist nl[3]; char *ref = dlsym(RTLD_DEFAULT, "kCFPasteboardGeneral");
    memset(nl, 0, sizeof nl); nl[0].n_un.n_name = "___CFPasteboardClientPort"; nl[1].n_un.n_name = "_kCFPasteboardGeneral";
    if (!ref || nlist("/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation", nl) || !nl[0].n_value || !nl[1].n_value) return 0;
    return (CFMessagePortRef *)(ref + (nl[0].n_value - nl[1].n_value));
}
static void cl_pb_attach_port(void)
{
    static CFMessagePortRef *slot; static int looked; static CFMessagePortRef have; CFMessagePortRef port; CFRunLoopSourceRef src;
    if (!looked) { looked = 1; slot = cl_pb_client_port(); }
    port = slot ? *slot : 0;
    if (!port || port == have) { static int told; if (!port && !told++) fprintf(stderr, "[pb] no pasteboard client port (symbol at %p)\n", slot); return; }
    if (CFGetTypeID(port) != CFMessagePortGetTypeID() || !(src = CFMessagePortCreateRunLoopSource(0, port, 0))) { fprintf(stderr, "[pb] can't serve the pasteboard client port\n"); have = port; return; }
    CFRunLoopAddSource(CFRunLoopGetCurrent(), src, kCFRunLoopCommonModes); CFRunLoopAddSource(CFRunLoopGetCurrent(), src, CFSTR("__kCFPasteboardPrivateMode"));
    CFRelease(src); have = port;
    fprintf(stderr, "[pb] serving the pasteboard client port\n");
}
static void cl_keep_clipboard(void)
{
    int i, n; struct cl_promise todo[64];
    pthread_mutex_lock(&cl_pm); n = cl_npromises; memcpy(todo, cl_promises, n * sizeof todo[0]); cl_npromises = 0; pthread_mutex_unlock(&cl_pm);
    for (i = 0; i < n; i++) {
        OSStatus e = cl_keeper ? cl_keeper(todo[i].pb, todo[i].item, todo[i].flavor, cl_keeper_ctx) : -1;
        char t[128] = ""; CFStringGetCString(todo[i].flavor, t, sizeof t, kCFStringEncodingUTF8);
        if (cfg_get("CLASSICUS_CLIP_LOG")) fprintf(stderr, "[clip] kept promise %s: %ld\n", t, (long)e);
        CFRelease(todo[i].flavor);
    }
}
static pthread_mutex_t cl_pb_m = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t cl_pb_c = PTHREAD_COND_INITIALIZER; static double cl_clip_due;
/* TBE's clipboard keeper waits for Mac OS 9 by running the run loop with no timeout in a tight loop: rest a little */
static pthread_t cl_pb_self;
static SInt32 cl_CFRunLoopRunInMode(CFStringRef mode, CFTimeInterval t, Boolean one)
{
    SInt32 r = CFRunLoopRunInMode(mode, t, one);
    if (t <= 0 && cl_pb_self && pthread_equal(pthread_self(), cl_pb_self)) usleep(3000);
    return r;
}
DYLD_INTERPOSE(cl_CFRunLoopRunInMode, CFRunLoopRunInMode)
static void *cl_pb_thread(void *arg)
{
    cl_pb_self = pthread_self();
    for (;;) {
        pthread_mutex_lock(&cl_pb_m);
        while (!cl_clip_due) pthread_cond_wait(&cl_pb_c, &cl_pb_m);
        while (cl_clip_due > CFAbsoluteTimeGetCurrent()) { pthread_mutex_unlock(&cl_pb_m); usleep(50000); pthread_mutex_lock(&cl_pb_m); }   /* more flavors move it on */
        cl_clip_due = 0; pthread_mutex_unlock(&cl_pb_m);
        cl_keep_clipboard();
    }
    return 0;
}
/* a promised flavor was put on the clipboard: keep it 0.2 s after the last one */
static void cl_clip_promised(void)
{
    static int started;
    pthread_mutex_lock(&cl_pb_m); cl_clip_due = CFAbsoluteTimeGetCurrent() + 0.2;
    if (!started) { pthread_t th; started = 1; pthread_create(&th, 0, cl_pb_thread, 0); pthread_detach(th); }
    pthread_cond_signal(&cl_pb_c); pthread_mutex_unlock(&cl_pb_m);
}
#define TBE_DragKeeper ((void *)0x5e05bc90)
static int cl_drag_log(void) { static int v = -1; if (v < 0) { const char *c = cfg_get("CLASSICUS_DRAG_LOG"); v = c ? atoi(c) : 0; } return v; }
static PasteboardRef cl_drag_pb;
static OSStatus cl_drag_keeper(PasteboardRef pb, PasteboardItemID item, CFStringRef flavor, void *ctx)
{
    OSStatus e; char t[128] = ""; if (flavor) CFStringGetCString(flavor, t, sizeof t, kCFStringEncodingUTF8);
    if (cl_drag_log()) fprintf(stderr, "[drag] %.3f keeper(item %lx, %s) called on thread %p\n", CFAbsoluteTimeGetCurrent(), (unsigned long)item, t, pthread_self());
    e = ((cl_keeper_fn)TBE_DragKeeper)(pb, item, flavor, ctx);
    if (cl_drag_log()) fprintf(stderr, "[drag] %.3f keeper(%s) = %ld\n", CFAbsoluteTimeGetCurrent(), t, (long)e);
    return e;
}
extern OSStatus CoreDragStartDragging(long,long,long,long,long,long,long,long);
static long cl_CoreDragStartDragging(long a,long b,long c,long d,long e,long f,long g,long h)
{
    long r; if (cl_drag_log()) fprintf(stderr, "[drag] %.3f CoreDragStartDragging(%lx, actions %lx) on thread %p\n", CFAbsoluteTimeGetCurrent(), a, d, pthread_self());
    if (cl_is_105()) cl_pb_attach_port();
    r = CoreDragStartDragging(a,b,c,d,e,f,g,h);
    if (cl_drag_log()) fprintf(stderr, "[drag] %.3f CoreDragStartDragging = %ld\n", CFAbsoluteTimeGetCurrent(), r);
    return r;
}
DYLD_INTERPOSE(cl_CoreDragStartDragging, CoreDragStartDragging)
/* Drops on Classic windows. 10.4 files drag handlers under the connection given to CoreDragRegisterClient (TBE's own, which
   owns the Classic windows); 10.5 ignores that argument and files them under the process's default connection, so a drag
   over a Classic window finds no handlers. Use 10.5's ...OnConnection calls with TBE's connection. */
static long cl_drag_cid;
extern OSStatus CoreDragRegisterClient(long);
static long cl_CoreDragRegisterClient(long cid,long b,long c,long d,long e,long f,long g,long h)
{ cl_drag_cid = cid; if (cl_drag_log()) fprintf(stderr, "[drag] CoreDragRegisterClient(%lx)\n", cid); return CoreDragRegisterClient(cid); }
DYLD_INTERPOSE(cl_CoreDragRegisterClient, CoreDragRegisterClient)
#define CL_DRAG_INSTALL(fn) extern long fn(long,long,long,long); \
static long cl_##fn(long proc,long win,long ref,long out,long e,long f,long g,long h) { \
    static long (*on)(long,long,long,long,long); static int looked; long r; if (!looked) { looked = 1; on = dlsym(RTLD_DEFAULT, #fn "OnConnection"); } \
    r = on && cl_drag_cid ? on(cl_drag_cid, win, proc, ref, out) : fn(proc, win, ref, out); \
    if (cl_drag_log()) fprintf(stderr, "[drag] " #fn "(window %lx) = %ld\n", win, r); return r; } \
DYLD_INTERPOSE(cl_##fn, fn)
CL_DRAG_INSTALL(CoreDragInstallTrackingHandler)
CL_DRAG_INSTALL(CoreDragInstallReceiveHandler)
#define CL_DRAG_REMOVE(fn) extern long fn(long,long); \
static long cl_##fn(long proc,long win,long c,long d,long e,long f,long g,long h) { \
    static long (*on)(long,long,long); static int looked; if (!looked) { looked = 1; on = dlsym(RTLD_DEFAULT, #fn "OnConnection"); } \
    return on && cl_drag_cid ? on(cl_drag_cid, proc, win) : fn(proc, win); } \
DYLD_INTERPOSE(cl_##fn, fn)
CL_DRAG_REMOVE(CoreDragRemoveTrackingHandler)
CL_DRAG_REMOVE(CoreDragRemoveReceiveHandler)
static OSStatus cl_PasteboardSetPromiseKeeper(PasteboardRef pb, PasteboardPromiseKeeperProcPtr fn, void *ctx)
{
    /* A drag has its own pasteboard and keeper. Those promises are kept when the drop asks for them; keeping them from
       the clipboard's thread asked Mac OS 9 for data in the middle of the drag, or of a drag already disposed of. */
    if ((void *)fn == TBE_DragKeeper) { cl_drag_pb = pb; return PasteboardSetPromiseKeeper(pb, (PasteboardPromiseKeeperProcPtr)cl_drag_keeper, ctx); }
    cl_keeper = (cl_keeper_fn)fn; cl_keeper_ctx = ctx;
    return PasteboardSetPromiseKeeper(pb, fn, ctx);
}
DYLD_INTERPOSE(cl_PasteboardSetPromiseKeeper, PasteboardSetPromiseKeeper)
static OSStatus cl_PasteboardPutItemFlavor(PasteboardRef pb, PasteboardItemID item, CFStringRef flavor, CFDataRef data, PasteboardFlavorFlags flags)
{
    OSStatus r = PasteboardPutItemFlavor(pb, item, flavor, data, flags);
    static int keep = -1;
    if (keep < 0) { const char *v = cfg_get("CLASSICUS_KEEP_PROMISES"); keep = v ? atoi(v) : cl_is_105(); }
    if (pb == cl_drag_pb) {
        if (cl_drag_log()) { char t[128] = ""; if (flavor) CFStringGetCString(flavor, t, sizeof t, kCFStringEncodingUTF8);
            fprintf(stderr, "[drag] flavor %s item %lx flags %lx: %ld bytes%s = %ld\n", t, (unsigned long)item, (unsigned long)flags, data ? (long)CFDataGetLength(data) : 0, data ? "" : " (promised)", (long)r); }
        return r;
    }
    if (r == noErr && !data && keep && flavor) {
        pthread_mutex_lock(&cl_pm);
        if (cl_npromises < 64) { cl_promises[cl_npromises].pb = pb; cl_promises[cl_npromises].item = item; cl_promises[cl_npromises].flavor = CFRetain(flavor); cl_npromises++; }
        pthread_mutex_unlock(&cl_pm);
        cl_clip_promised();
    }
    return r;
}
DYLD_INTERPOSE(cl_PasteboardPutItemFlavor, PasteboardPutItemFlavor)
/* ---- Safety net: never let Classic shut down, restart or log out the Mac OS X session. TBE forwards some Apple
   Events from Mac OS 9 to Mac OS X (Classic Support hands documents to the Finder, for one); drop the
   'aevt'/'shut','rest','rlgo','logo' ones on their way out. ---- */
static int cl_is_session_event(const AppleEvent *ae)
{
    AEEventClass c = 0; AEEventID i = 0; DescType t; Size sz;
    if (!ae) return 0;
    if (AEGetAttributePtr(ae, keyEventClassAttr, typeType, &t, &c, sizeof c, &sz) || AEGetAttributePtr(ae, keyEventIDAttr, typeType, &t, &i, sizeof i, &sz)) return 0;
    if (c != kCoreEventClass) return 0;
    if (i == 'shut' || i == 'rest' || i == 'rlgo' || i == 'logo' || i == 'rrst' || i == 'rsdn') {
        fprintf(stderr, "[classicus] blocked Apple Event 'aevt'/'%.4s' from Classic to Mac OS X\n", (char *)&i);
        return 1;
    }
    return 0;
}
static void cl_ae_desc(const AppleEvent *ae, char *out, size_t n)
{
    AEEventClass c = 0; AEEventID i = 0; DescType t; Size sz; AEAddressDesc tg; char a[80] = "";
    AEGetAttributePtr(ae, keyEventClassAttr, typeType, &t, &c, sizeof c, &sz);
    AEGetAttributePtr(ae, keyEventIDAttr, typeType, &t, &i, sizeof i, &sz);
    if (!AEGetAttributeDesc(ae, keyAddressAttr, typeWildCard, &tg)) { UInt32 d[3] = {0,0,0}; AEGetDescData(&tg, d, sizeof d);
        snprintf(a, sizeof a, "'%.4s' %lx %lx", (char *)&tg.descriptorType, (unsigned long)d[0], (unsigned long)d[1]); AEDisposeDesc(&tg); }
    snprintf(out, n, "'%.4s'/'%.4s' -> %s", (char *)&c, (char *)&i, a);
}
static int cl_ae_log(void) { static int v = -1; if (v < 0) { const char *c = cfg_get("CLASSICUS_AE_LOG"); v = c ? atoi(c) : 0; } return v; }
/* The Mac OS 9 Finder asks every process it knows to quit when it quits, restarts or shuts down. In Classic it knows Mac OS X's
   processes too, and really did quit the Mac OS X Finder and System Preferences. Its quit events are for Mac OS 9 only. */
static int cl_finder_quits_host(const AppleEvent *ae)
{
    DescType t, cls = 0, id = 0; Size sz;
    if (!cl_finder_ran) return 0;   /* not "is it the current process": the events also leave while another one is */
    if (AEGetAttributePtr(ae, keyEventClassAttr, typeType, &t, &cls, sizeof cls, &sz) || AEGetAttributePtr(ae, keyEventIDAttr, typeType, &t, &id, sizeof id, &sz)) return 0;
    if (cls != kCoreEventClass || !(id == kAEQuitApplication || id == kAEShutDown || id == 'rest' || id == 'rrst' || id == 'rsdn' || id == 'logo' || id == 'rlgo')) return 0;
    {   /* it waits for each of them to quit and gives up if one can't be asked: say that this one has */
        ProcessSerialNumber tp; if (AEGetAttributePtr(ae, keyAddressAttr, typeProcessSerialNumber, &t, &tp, sizeof tp, &sz) || tp.highLongOfPSN) return 0;
        if (cl_kid(tp.lowLongOfPSN)) return 0;
        fprintf(stderr, "[classicus] kept the Mac OS 9 Finder's quit event from Mac OS X's process %lx\n", (unsigned long)tp.lowLongOfPSN);
        cl_synth(0x15, 8, tp.lowLongOfPSN); cl_poke(); }
    return 1;
}
static OSStatus cl_AESendMessage(const AppleEvent *ae, AppleEvent *reply, AESendMode mode, long timeout)
{
    OSStatus r; static int nerr;
    if (cl_is_session_event(ae)) return errAEEventNotHandled;
    if (cl_unwanted_answer(ae)) { static int nd; if (nd++ < 3) fprintf(stderr, "[ae] dropped the answer to our own event\n"); return noErr; }
    {   /* An Apple Event from one Mac OS 9 process to another (e.g. 'aevt'/'amis', the Apple menu asking the Finder -
           Classic Support - to open an item) is addressed by PSN. Our child PSNs are fake on 10.5, so the host can't
           deliver it (-600): send it to the child's Apple Event port instead, as TBE does on 10.4. */
        ProcessSerialNumber tp; DescType t; Size sz; struct cl_child *k;
        if (!AEGetAttributePtr(ae, keyAddressAttr, typeProcessSerialNumber, &t, &tp, sizeof tp, &sz) && cl_is_fake(&tp) && (k = cl_kid(tp.lowLongOfPSN)) && k->aeport) {
            AppleEvent dup = {typeNull, 0}; AEDesc target = {typeNull, 0}; mach_port_t port = k->aeport;
            r = AEDuplicateDesc(ae, &dup);
            if (!r) r = AECreateDesc(typeMachPort, &port, sizeof port, &target);
            if (!r) r = AEPutAttributeDesc(&dup, keyAddressAttr, &target);
            if (!r) r = AESendMessage(&dup, reply, mode, timeout);
            if (cl_ae_log() || r) { char d[160]; cl_ae_desc(ae, d, sizeof d); fprintf(stderr, "[ae] AESendMessage(%s, mode %lx) -> %s port 0x%x = %ld\n", d, (long)mode, k->name, port, (long)r); }
            AEDisposeDesc(&dup); AEDisposeDesc(&target);
            return r;
        }
        if (cl_finder_quits_host(ae)) return noErr;
        if (!AEGetAttributePtr(ae, keyAddressAttr, typeProcessSerialNumber, &t, &tp, sizeof tp, &sz) && !tp.highLongOfPSN && cl_m2h(tp.lowLongOfPSN) != tp.lowLongOfPSN) {
            AppleEvent dup = {typeNull, 0};   /* to a Mac OS X process: its real PSN */
            tp.lowLongOfPSN = cl_m2h(tp.lowLongOfPSN);
            r = AEDuplicateDesc(ae, &dup);
            if (!r) r = AEPutAttributePtr(&dup, keyAddressAttr, typeProcessSerialNumber, &tp, sizeof tp);
            if (!r) r = AESendMessage(&dup, reply, mode, timeout);
            if (cl_ae_log() || r) { char d[160]; cl_ae_desc(ae, d, sizeof d); fprintf(stderr, "[ae] AESendMessage(%s, mode %lx) -> host psn %lx = %ld\n", d, (long)mode, (unsigned long)tp.lowLongOfPSN, (long)r); }
            AEDisposeDesc(&dup); return r;
        }
    }
    r = AESendMessage(ae, reply, mode, timeout);
    if (cl_ae_log() || (r && nerr++ < 40)) { char d[160]; cl_ae_desc(ae, d, sizeof d); fprintf(stderr, "[ae] AESendMessage(%s, mode %lx) = %ld\n", d, (long)mode, (long)r); }
    return r;
}
DYLD_INTERPOSE(cl_AESendMessage, AESendMessage)

/* ---- Sound diagnostics (CLASSICUS_AUDIO_LOG=1): log the host CoreAudio calls Mac OS 9's Sound Manager makes and,
   every ~2 s while the device runs, how many buffers it filled and their peak level. ---- */
#include <CoreAudio/CoreAudio.h>
static AudioDeviceIOProc cl_au_proc; static void *cl_au_client; static unsigned long cl_au_calls; static float cl_au_peak;
static int cl_au_log(void) { static int v = -1; if (v < 0) { const char *c = cfg_get("CLASSICUS_AUDIO_LOG"); v = c && atoi(c); } return v; }
static OSStatus cl_au_wrap(AudioDeviceID dev, const AudioTimeStamp *now, const AudioBufferList *in, const AudioTimeStamp *it,
                           AudioBufferList *out, const AudioTimeStamp *ot, void *cl)
{
    OSStatus r = cl_au_proc(dev, now, in, it, out, ot, cl_au_client); UInt32 b, i;
    for (b = 0; out && b < out->mNumberBuffers; b++) { float *f = out->mBuffers[b].mData; UInt32 n = out->mBuffers[b].mDataByteSize / 4;
        for (i = 0; f && i < n; i += 4) { float a = f[i] < 0 ? -f[i] : f[i]; if (a > cl_au_peak) cl_au_peak = a; } }
    if (++cl_au_calls % 200 == 0) { fprintf(stderr, "[classicus] audio: %lu buffers, peak %.3f\n", cl_au_calls, cl_au_peak); cl_au_peak = 0; }
    return r;
}
static OSStatus cl_AudioDeviceAddIOProc(AudioDeviceID dev, AudioDeviceIOProc proc, void *client)
{
    OSStatus r;
    if (!cl_au_log()) return AudioDeviceAddIOProc(dev, proc, client);
    cl_au_proc = proc; cl_au_client = client; r = AudioDeviceAddIOProc(dev, cl_au_wrap, client);
    fprintf(stderr, "[classicus] AudioDeviceAddIOProc(dev %lu) = %ld\n", (unsigned long)dev, (long)r); return r;
}
DYLD_INTERPOSE(cl_AudioDeviceAddIOProc, AudioDeviceAddIOProc)
static OSStatus cl_AudioDeviceRemoveIOProc(AudioDeviceID dev, AudioDeviceIOProc proc)
{
    if (cl_au_log() && proc == cl_au_proc) proc = cl_au_wrap;
    return AudioDeviceRemoveIOProc(dev, proc);
}
DYLD_INTERPOSE(cl_AudioDeviceRemoveIOProc, AudioDeviceRemoveIOProc)
static OSStatus cl_AudioDeviceStart(AudioDeviceID dev, AudioDeviceIOProc proc)
{
    OSStatus r;
    if (cl_au_log() && proc == cl_au_proc) proc = cl_au_wrap;
    r = AudioDeviceStart(dev, proc);
    if (cl_au_log()) fprintf(stderr, "[classicus] AudioDeviceStart(dev %lu) = %ld\n", (unsigned long)dev, (long)r);
    return r;
}
DYLD_INTERPOSE(cl_AudioDeviceStart, AudioDeviceStart)
static OSStatus cl_AudioDeviceStop(AudioDeviceID dev, AudioDeviceIOProc proc)
{
    OSStatus r;
    if (cl_au_log() && proc == cl_au_proc) proc = cl_au_wrap;
    r = AudioDeviceStop(dev, proc);
    if (cl_au_log()) fprintf(stderr, "[classicus] AudioDeviceStop(dev %lu) = %ld after %lu buffers\n", (unsigned long)dev, (long)r, cl_au_calls);
    return r;
}
DYLD_INTERPOSE(cl_AudioDeviceStop, AudioDeviceStop)
static OSStatus cl_AudioHardwareGetProperty(AudioHardwarePropertyID id, UInt32 *sz, void *data)
{
    OSStatus r = AudioHardwareGetProperty(id, sz, data);
    if (cl_au_log()) fprintf(stderr, "[classicus] AudioHardwareGetProperty('%.4s', %lu) = %ld -> %lx\n", (char *)&id, sz ? (unsigned long)*sz : 0, (long)r, (data && sz && *sz >= 4) ? (unsigned long)*(UInt32 *)data : 0);
    return r;
}
DYLD_INTERPOSE(cl_AudioHardwareGetProperty, AudioHardwareGetProperty)
static OSStatus cl_AudioDeviceGetProperty(AudioDeviceID dev, UInt32 ch, Boolean isIn, AudioDevicePropertyID id, UInt32 *sz, void *data)
{
    OSStatus r = AudioDeviceGetProperty(dev, ch, isIn, id, sz, data);
    if (cl_au_log()) fprintf(stderr, "[classicus] AudioDeviceGetProperty(dev %lu ch %lu in %d '%.4s', %lu) = %ld -> %lx\n", (unsigned long)dev, (unsigned long)ch, isIn, (char *)&id, sz ? (unsigned long)*sz : 0, (long)r, (data && sz && *sz >= 4 && !r) ? (unsigned long)*(UInt32 *)data : 0);
    return r;
}
DYLD_INTERPOSE(cl_AudioDeviceGetProperty, AudioDeviceGetProperty)
static OSStatus cl_AudioDeviceSetProperty(AudioDeviceID dev, const AudioTimeStamp *t, UInt32 ch, Boolean isIn, AudioDevicePropertyID id, UInt32 sz, const void *data)
{
    OSStatus r = AudioDeviceSetProperty(dev, t, ch, isIn, id, sz, data);
    if (cl_au_log()) fprintf(stderr, "[classicus] AudioDeviceSetProperty(dev %lu '%.4s', %lu) = %ld\n", (unsigned long)dev, (char *)&id, (unsigned long)sz, (long)r);
    return r;
}
DYLD_INTERPOSE(cl_AudioDeviceSetProperty, AudioDeviceSetProperty)
static OSStatus cl_AudioDeviceGetPropertyInfo(AudioDeviceID dev, UInt32 ch, Boolean isIn, AudioDevicePropertyID id, UInt32 *sz, Boolean *w)
{
    OSStatus r = AudioDeviceGetPropertyInfo(dev, ch, isIn, id, sz, w);
    if (cl_au_log()) fprintf(stderr, "[classicus] AudioDeviceGetPropertyInfo(dev %lu '%.4s') = %ld size %lu\n", (unsigned long)dev, (char *)&id, (long)r, sz ? (unsigned long)*sz : 0);
    return r;
}
DYLD_INTERPOSE(cl_AudioDeviceGetPropertyInfo, AudioDeviceGetPropertyInfo)
static void cl_AlertSoundPlay(void) { if (cl_au_log()) fprintf(stderr, "[classicus] AlertSoundPlay\n"); AlertSoundPlay(); }
DYLD_INTERPOSE(cl_AlertSoundPlay, AlertSoundPlay)
/* ---- Classic networking diagnostics (CLASSICUS_NET_LOG=1): the ndrv socket and SharedIP ioctls ---- */
#include <sys/socket.h>
#include <sys/ioctl.h>
static int cl_net_log(void) { static int v = -1; if (v < 0) { const char *c = cfg_get("CLASSICUS_NET_LOG"); v = c && atoi(c); } return v; }
static int cl_socket(int d, int t, int p) { int r = socket(d, t, p); if (cl_net_log()) fprintf(stderr, "[net] socket(%d, %d, %d) = %d errno %d\n", d, t, p, r, r < 0 ? errno : 0); return r; }
DYLD_INTERPOSE(cl_socket, socket)
static int cl_bind(int s, const struct sockaddr *a, socklen_t l) { int r = bind(s, a, l); if (cl_net_log()) { char b[40] = ""; int i; for (i = 0; i < (int)l && i < 16; i++) sprintf(b + i * 2, "%02x", ((unsigned char *)a)[i]); fprintf(stderr, "[net] bind(%d, %s, %d) = %d errno %d\n", s, b, (int)l, r, r < 0 ? errno : 0); } return r; }
DYLD_INTERPOSE(cl_bind, bind)
static int cl_setsockopt(int s, int lv, int nm, const void *v, socklen_t l) { int r = setsockopt(s, lv, nm, v, l); if (cl_net_log()) fprintf(stderr, "[net] setsockopt(%d, %d, %d, len %d) = %d errno %d\n", s, lv, nm, (int)l, r, r < 0 ? errno : 0); return r; }
DYLD_INTERPOSE(cl_setsockopt, setsockopt)
static int cl_ioctl(int fd, unsigned long req, char *arg) { int r = ioctl(fd, req, arg); if (cl_net_log() && (r < 0 || ((req >> 8) & 0xff) != 't')) fprintf(stderr, "[net] ioctl(%d, %08lx) = %d errno %d\n", fd, req, r, r < 0 ? errno : 0); return r; }
DYLD_INTERPOSE(cl_ioctl, ioctl)
extern OSStatus AESendWithMach(long,long,long,long,long,long,long,long);
/* PSNs in incoming events (the sender's), as TBE and Mac OS 9 know them */
static OSErr cl_AEGetAttributePtr(const AppleEvent *ae, AEKeyword k, DescType want, DescType *got, void *p, Size max, Size *sz)
{
    DescType t = 0; OSErr e = AEGetAttributePtr(ae, k, want, &t, p, max, sz);
    if (got) *got = t;
    if (!e && t == typeProcessSerialNumber && p && max >= 8) cl_psn_out((long)p);
    return e;
}
DYLD_INTERPOSE(cl_AEGetAttributePtr, AEGetAttributePtr)
static OSStatus cl_AESendWithMach(long a,long b,long c,long d,long e,long f,long g,long h)
{
    if (cl_ae_log()) { char dd[160]; cl_ae_desc((const AppleEvent *)a, dd, sizeof dd); fprintf(stderr, "[ae] AESendWithMach(%s)\n", dd); }
    if (cl_is_session_event((const AppleEvent *)a)) return errAEEventNotHandled;
    if (cl_finder_quits_host((const AppleEvent *)a)) return noErr;
    return AESendWithMach(a,b,c,d,e,f,g,h);
}
DYLD_INTERPOSE(cl_AESendWithMach, AESendWithMach)
/* Experiment / workaround: hide AltiVec from Mac OS 9 (CLASSICUS_NO_ALTIVEC=1): TBE builds Mac OS 9's device tree
   from the host's; drop the cpu "altivec" property. */
static CFTypeRef cl_IORegistryEntryCreateCFProperty(io_registry_entry_t e, CFStringRef key, CFAllocatorRef al, IOOptionBits o)
{
    static int off = -1;
    if (off < 0) { const char *v = cfg_get("CLASSICUS_NO_ALTIVEC"); off = v ? atoi(v) : 0; }
    if (cfg_get("CLASSICUS_IOREG_LOG") && key) { char k[64] = ""; CFStringGetCString(key, k, sizeof k, kCFStringEncodingUTF8); fprintf(stderr, "[ioreg] property %s\n", k); }
    if (off >= 2 && key && CFStringCompare(key, CFSTR("cpu-version"), 0) == kCFCompareEqualTo) {
        /* NO_ALTIVEC=2: also present the CPU as a 750 (G3), so Mac OS 9 cannot infer AltiVec from the PVR */
        UInt8 g3[4] = { 0x00, 0x08, 0x83, 0x11 };
        fprintf(stderr, "[classicus] presenting cpu-version 0x00088311 (750) to Mac OS 9\n");
        return CFDataCreate(al, g3, 4);
    }
    if (off && key && CFStringCompare(key, CFSTR("altivec"), 0) == kCFCompareEqualTo) { fprintf(stderr, "[classicus] hiding the cpu altivec property from Mac OS 9\n"); return NULL; }
    return IORegistryEntryCreateCFProperty(e, key, al, o);
}
DYLD_INTERPOSE(cl_IORegistryEntryCreateCFProperty, IORegistryEntryCreateCFProperty)
static int cl_no_altivec(void) { static int off = -1; if (off < 0) { const char *v = cfg_get("CLASSICUS_NO_ALTIVEC"); off = v ? atoi(v) : 0; } return off; }
static kern_return_t cl_IORegistryEntryCreateCFProperties(io_registry_entry_t e, CFMutableDictionaryRef *p, CFAllocatorRef al, IOOptionBits o)
{
    kern_return_t r = IORegistryEntryCreateCFProperties(e, p, al, o);
    if (r == KERN_SUCCESS && p && *p && cl_no_altivec() && CFDictionaryContainsKey(*p, CFSTR("altivec"))) {
        CFDictionaryRemoveValue(*p, CFSTR("altivec")); fprintf(stderr, "[classicus] removed altivec from a properties dictionary\n");
    }
    return r;
}
DYLD_INTERPOSE(cl_IORegistryEntryCreateCFProperties, IORegistryEntryCreateCFProperties)
static OSErr cl_Gestalt(OSType sel, SInt32 *resp)
{
    OSErr r = Gestalt(sel, resp);
    if (r == noErr && resp && cl_no_altivec() && (sel == 'ppcf' || sel == 'cpuf')) {
        if (*resp & (1 << 4)) fprintf(stderr, "[classicus] Gestalt('%.4s') %lx: vector bit cleared\n", (char *)&sel, (long)*resp);
        *resp &= ~(1 << 4);
    }
    return r;
}
DYLD_INTERPOSE(cl_Gestalt, Gestalt)
static int cl_sysctl(int *name, u_int nl, void *old, size_t *oldl, void *nw, size_t nwl)
{
    int r = sysctl(name, nl, old, oldl, nw, nwl);
    if (r == 0 && nl >= 2 && name[0] == CTL_HW && name[1] == HW_VECTORUNIT && old && cl_no_altivec()) {
        fprintf(stderr, "[classicus] sysctl hw.vectorunit -> 0\n"); *(int *)old = 0;
    }
    return r;
}
DYLD_INTERPOSE(cl_sysctl, sysctl)
/* ---- PIL table (0x5e082dc0..0x5e082e5c): host drawing helpers Mac OS 9's QuickDraw calls. CLASSICUS_PIL_LOG=n
   counts every call and logs the first n calls of each entry; counts print every 3 s while non-zero. ---- */
#define PIL_BASE 0x5e082dc0UL
#define PIL_N 40
static bal_fn pil_orig[PIL_N]; static volatile int pil_cnt[PIL_N]; static int pil_lim;
#define PILT(i) static long pil_t##i(long a,long b,long c,long d,long e,long f,long g,long h) { long r = pil_orig[i](a,b,c,d,e,f,g,h); \
    if (++pil_cnt[i] <= pil_lim) fprintf(stderr, "[pil] #%d (0x%lx)(%lx, %lx, %lx, %lx, %lx, %lx) = %lx\n", i, (unsigned long)pil_orig[i], a,b,c,d,e,f, r); return r; }
PILT(0) PILT(1) PILT(2) PILT(3) PILT(4) PILT(5) PILT(6) PILT(7) PILT(8) PILT(9)
PILT(10) PILT(11) PILT(12) PILT(13) PILT(14) PILT(15) PILT(16) PILT(17) PILT(18) PILT(19)
PILT(20) PILT(21) PILT(22) PILT(23) PILT(24) PILT(25) PILT(26) PILT(27) PILT(28) PILT(29)
PILT(30) PILT(31) PILT(32) PILT(33) PILT(34) PILT(35) PILT(36) PILT(37) PILT(38) PILT(39)
static void *pil_tramp[PIL_N] = { pil_t0,pil_t1,pil_t2,pil_t3,pil_t4,pil_t5,pil_t6,pil_t7,pil_t8,pil_t9,pil_t10,pil_t11,pil_t12,pil_t13,pil_t14,pil_t15,pil_t16,pil_t17,pil_t18,pil_t19,
    pil_t20,pil_t21,pil_t22,pil_t23,pil_t24,pil_t25,pil_t26,pil_t27,pil_t28,pil_t29,pil_t30,pil_t31,pil_t32,pil_t33,pil_t34,pil_t35,pil_t36,pil_t37,pil_t38,pil_t39 };
static void *pil_stats_thread(void *x)
{
    int last[PIL_N] = {0};
    for (;;) { int i, any = 0; char buf[1024]; int o = 0; sleep(3);
        for (i = 0; i < PIL_N; i++) if (pil_cnt[i] != last[i]) { o += snprintf(buf + o, sizeof buf - o, " #%d:%d", i, pil_cnt[i] - last[i]); last[i] = pil_cnt[i]; any = 1; }
        if (any) fprintf(stderr, "[pil sum]%s\n", buf); }
    return x;
}
/* PIL #28 (0x5e0604ac) opens the display's IOFramebuffer CFPlugIn; with it, Mac OS 9's QuickDraw sends fills
   (PIL #25, 0x5e060868) to the real framebuffer instead of drawing them into Classic's buffer. On 10.4 TBE never
   gets there; on 10.5 it does, and every fill (erase, theme backgrounds, title-bar stripes, highlight) is lost.
   Refuse the open (CLASSICUS_NO_FB_ACCEL, default on 10.5) so Mac OS 9 draws fills in software. */
static long pil_no_fb_open(long a,long b,long c,long d,long e,long f,long g,long h)
{ static int n; if (n++ < 3) fprintf(stderr, "[classicus] refused the IOFramebuffer plug-in for display %lx (fills stay in software)\n", a); return -1; }
static int cl_is_105(void);
static void classicus_fix_pil(void)
{
    const char *v = cfg_get("CLASSICUS_NO_FB_ACCEL"); bal_fn *p = (bal_fn *)(PIL_BASE + 4 * 28);
    if (!(v ? atoi(v) : cl_is_105())) return;
    if ((unsigned long)*p != 0x5e0604acUL) { fprintf(stderr, "[classicus] PIL #28 = 0x%lx, not patched\n", (unsigned long)*p); return; }
    *p = (bal_fn)pil_no_fb_open;
}
static void classicus_trace_pil(void)
{
    const char *v = cfg_get("CLASSICUS_PIL_LOG"); int i; pthread_t t;
    classicus_fix_pil();
    if (!v) return;
    pil_lim = atoi(v);
    for (i = 0; i < PIL_N; i++) { bal_fn *p = (bal_fn *)(PIL_BASE + 4 * i); pil_orig[i] = *p; *p = (bal_fn)pil_tramp[i]; }
    pthread_create(&t, 0, pil_stats_thread, 0);
    fprintf(stderr, "[classicus] tracing the PIL table (%d entries)\n", PIL_N);
}
static bal_fn o_icseed, o_icstart;
static long h_icseed(long a,long b,long c,long d,long e,long f,long g,long h)
{ long r = o_icseed(a,b,c,d,e,f,g,h); { const char *v = cfg_get("CLASSICUS_IC_SEED_ADD"); if (r == 0 && b && v) *(long *)b += strtol(v, 0, 0); }
  if (cfg_get("CLASSICUS_IC_LOG")) fprintf(stderr, "[ic] ICGetSeed(%lx) = %ld seed %ld\n", a, r, b ? *(long *)b : -1);
  { static int once; const char *w = cfg_get("CLASSICUS_IC_WINDOW"); if (w && !once++) bal_window = atoi(w); }
  return r; }
static long h_icstart(long a,long b,long c,long d,long e,long f,long g,long h)
{ long r; const char *v = cfg_get("CLASSICUS_IC_FAIL");
  if (v && atoi(v)) { if (a) *(long *)a = 0; fprintf(stderr, "[ic] ICStart('%.4s') refused (%d)\n", (char *)&b, atoi(v)); return -atoi(v); }
  r = o_icstart(a,b,c,d,e,f,g,h); if (cfg_get("CLASSICUS_IC_LOG")) fprintf(stderr, "[ic] ICStart('%.4s') = %ld inst %lx\n", (char *)&b, r, a ? *(long *)a : 0); return r; }
/* every other BAL Internet Config call, logged with CLASSICUS_IC_LOG */
static bal_fn o_ICStop; static long h_ICStop(long a,long b,long c,long d,long e,long f,long g,long h) { long r = o_ICStop(a,b,c,d,e,f,g,h); if (cfg_get("CLASSICUS_IC_LOG")) fprintf(stderr, "[ic] ICStop(%lx, %lx, %lx, %lx, %lx) = %ld\n", a, b, c, d, e, r); return r; }
static bal_fn o_ICGetVersion; static long h_ICGetVersion(long a,long b,long c,long d,long e,long f,long g,long h) { long r = o_ICGetVersion(a,b,c,d,e,f,g,h); if (cfg_get("CLASSICUS_IC_LOG")) fprintf(stderr, "[ic] ICGetVersion(%lx, %lx, %lx, %lx, %lx) = %ld\n", a, b, c, d, e, r); return r; }
static bal_fn o_ICGetConfigName; static long h_ICGetConfigName(long a,long b,long c,long d,long e,long f,long g,long h) { long r = o_ICGetConfigName(a,b,c,d,e,f,g,h); if (cfg_get("CLASSICUS_IC_LOG")) fprintf(stderr, "[ic] ICGetConfigName(%lx, %lx, %lx, %lx, %lx) = %ld\n", a, b, c, d, e, r); return r; }
static bal_fn o_ICGetPerm; static long h_ICGetPerm(long a,long b,long c,long d,long e,long f,long g,long h) { long r = o_ICGetPerm(a,b,c,d,e,f,g,h); if (cfg_get("CLASSICUS_IC_LOG")) fprintf(stderr, "[ic] ICGetPerm(%lx, %lx, %lx, %lx, %lx) = %ld\n", a, b, c, d, e, r); return r; }
static bal_fn o_ICBegin; static long h_ICBegin(long a,long b,long c,long d,long e,long f,long g,long h) { long r = o_ICBegin(a,b,c,d,e,f,g,h); if (cfg_get("CLASSICUS_IC_LOG")) fprintf(stderr, "[ic] ICBegin(%lx, %lx, %lx, %lx, %lx) = %ld\n", a, b, c, d, e, r); return r; }
static bal_fn o_ICGetPref; static long h_ICGetPref(long a,long b,long c,long d,long e,long f,long g,long h) { long r = o_ICGetPref(a,b,c,d,e,f,g,h);
  /* 10.5 answers icPrefDataErr for some preferences it doesn't have (e.g. "646F6777*WebUnderlineLinks"); 10.4 says "not
     found", and Mac OS 9 programs then use their default. The Internet control panel gave up with "error -668". */
  if (r == -668) { static int nw; if (nw++ < 10) fprintf(stderr, "[ic] preference '%.*s': -668 -> not found\n", b ? *(unsigned char *)b : 0, b ? (char *)b + 1 : ""); r = -666; }
  if (cfg_get("CLASSICUS_IC_LOG")) fprintf(stderr, "[ic] ICGetPref(%lx, %lx, %lx, %lx, %lx) = %ld\n", a, b, c, d, e, r); return r; }
static bal_fn o_ICCountPref; static long h_ICCountPref(long a,long b,long c,long d,long e,long f,long g,long h) { long r = o_ICCountPref(a,b,c,d,e,f,g,h); if (cfg_get("CLASSICUS_IC_LOG")) fprintf(stderr, "[ic] ICCountPref(%lx, %lx, %lx, %lx, %lx) = %ld\n", a, b, c, d, e, r); return r; }
static bal_fn o_ICGetIndPref; static long h_ICGetIndPref(long a,long b,long c,long d,long e,long f,long g,long h) { long r = o_ICGetIndPref(a,b,c,d,e,f,g,h); if (cfg_get("CLASSICUS_IC_LOG")) fprintf(stderr, "[ic] ICGetIndPref(%lx, %lx, %lx, %lx, %lx) = %ld\n", a, b, c, d, e, r); return r; }
static bal_fn o_ICEnd; static long h_ICEnd(long a,long b,long c,long d,long e,long f,long g,long h) { long r = o_ICEnd(a,b,c,d,e,f,g,h); if (cfg_get("CLASSICUS_IC_LOG")) fprintf(stderr, "[ic] ICEnd(%lx, %lx, %lx, %lx, %lx) = %ld\n", a, b, c, d, e, r); return r; }
static bal_fn o_ICGetDefaultPref; static long h_ICGetDefaultPref(long a,long b,long c,long d,long e,long f,long g,long h) { long r = o_ICGetDefaultPref(a,b,c,d,e,f,g,h); if (cfg_get("CLASSICUS_IC_LOG")) fprintf(stderr, "[ic] ICGetDefaultPref(%lx, %lx, %lx, %lx, %lx) = %ld\n", a, b, c, d, e, r); return r; }
static bal_fn o_ICMapFilename; static long h_ICMapFilename(long a,long b,long c,long d,long e,long f,long g,long h) { long r = o_ICMapFilename(a,b,c,d,e,f,g,h); if (cfg_get("CLASSICUS_IC_LOG")) fprintf(stderr, "[ic] ICMapFilename(%lx, %lx, %lx, %lx, %lx) = %ld\n", a, b, c, d, e, r); return r; }
static bal_fn o_ICMapTypeCreator; static long h_ICMapTypeCreator(long a,long b,long c,long d,long e,long f,long g,long h) { long r = o_ICMapTypeCreator(a,b,c,d,e,f,g,h); if (cfg_get("CLASSICUS_IC_LOG")) fprintf(stderr, "[ic] ICMapTypeCreator(%lx, %lx, %lx, %lx, %lx) = %ld\n", a, b, c, d, e, r); return r; }
static bal_fn o_ICParseURL; static long h_ICParseURL(long a,long b,long c,long d,long e,long f,long g,long h) { long r = o_ICParseURL(a,b,c,d,e,f,g,h); if (cfg_get("CLASSICUS_IC_LOG")) fprintf(stderr, "[ic] ICParseURL(%lx, %lx, %lx, %lx, %lx) = %ld\n", a, b, c, d, e, r); return r; }
static void classicus_hook_ic_all(void) {
    hook_slot(0x5e083328, 0x5e03bb08, h_ICStop, &o_ICStop, "BALICStop");
    hook_slot(0x5e08332c, 0x5e03bb0c, h_ICGetVersion, &o_ICGetVersion, "BALICGetVersion");
    hook_slot(0x5e083330, 0x5e03bb10, h_ICGetConfigName, &o_ICGetConfigName, "BALICGetConfigName");
    hook_slot(0x5e083338, 0x5e03bb1c, h_ICGetPerm, &o_ICGetPerm, "BALICGetPerm");
    hook_slot(0x5e08333c, 0x5e03bb20, h_ICBegin, &o_ICBegin, "BALICBegin");
    hook_slot(0x5e083340, 0x5e03bb28, h_ICGetPref, &o_ICGetPref, "BALICGetPref");
    hook_slot(0x5e083348, 0x5e03bb30, h_ICCountPref, &o_ICCountPref, "BALICCountPref");
    hook_slot(0x5e08334c, 0x5e03bb34, h_ICGetIndPref, &o_ICGetIndPref, "BALICGetIndPref");
    hook_slot(0x5e083354, 0x5e03bb3c, h_ICEnd, &o_ICEnd, "BALICEnd");
    hook_slot(0x5e083358, 0x5e03bb40, h_ICGetDefaultPref, &o_ICGetDefaultPref, "BALICGetDefaultPref");
    hook_slot(0x5e083370, 0x5e03bcb4, h_ICMapFilename, &o_ICMapFilename, "BALICMapFilename");
    hook_slot(0x5e083374, 0x5e03bcb8, h_ICMapTypeCreator, &o_ICMapTypeCreator, "BALICMapTypeCreator");
    hook_slot(0x5e083364, 0x5e03bba8, h_ICParseURL, &o_ICParseURL, "BALICParseURL");
}
/* Mac OS 9's mouse driver (BlueBoxMouse) reads the mouse through these; logged with CLASSICUS_MOUSE_LOG=N */
static bal_fn o_mdget, o_mmove;
static int cl_mlog(void) { static int v = -1; if (v < 0) { const char *c = cfg_get("CLASSICUS_MOUSE_LOG"); v = c ? atoi(c) : 0; } return v; }
static long h_mdget(long a,long b,long c,long d,long e,long f,long g,long h)
{ long r = o_mdget(a,b,c,d,e,f,g,h); static int n; if (cl_mlog() && n++ < cl_mlog()) { fprintf(stderr, "[mouse] BALMouseDataGet(%lx, %lx, %lx, %lx) = %ld\n", a, b, c, d, r); if (a > 0x1000) dump_mem("mouse data a", a, 32); if (b > 0x1000) dump_mem("mouse data b", b, 32); } return r; }
static long h_mmove(long a,long b,long c,long d,long e,long f,long g,long h)
{ long r = o_mmove(a,b,c,d,e,f,g,h); static int n; if (cl_mlog() && n++ < cl_mlog()) fprintf(stderr, "[mouse] BALMouseMoveCheck(%lx, %lx, %lx) = %ld\n", a, b, c, r); return r; }
static void classicus_hook_bal(void)
{
    if (cfg_get("CLASSICUS_MOUSE_LOG")) { hook_slot(0x5e0824e4, 0x5e0503c4, h_mdget, &o_mdget, "BALMouseDataGet"); hook_slot(0x5e0824dc, 0x5e0504b0, h_mmove, &o_mmove, "BALMouseMoveCheck"); }
    classicus_hook_ic_all();
    classicus_trace_pil();
    hook_slot(0x5e083334, 0x5e03bb18, h_icseed, &o_icseed, "BALICGetSeed");
    hook_slot(0x5e083324, 0x5e03bb04, h_icstart, &o_icstart, "BALICStart");
    if (cfg_get("CLASSICUS_FS_LOG")) hook_slot(0x5e0820ac, 0x5e01fc48, h_fsd, &o_fsd, "BALFSDispatch");
    hook_slot(0x5e082c0c, 0x5e02df10, h_dcs, &o_dcs, "BALDebug_CString"); hook_slot(0x5e082c10, 0x5e02df80, h_dhex, &o_dhex, "BALDebug_HexInt"); hook_slot(0x5e082c14, 0x5e02dfec, h_ddec, &o_ddec, "BALDebug_DecInt"); hook_slot(0x5e082c1c, 0x5e02e0fc, h_dnl, &o_dnl, "BALDebug_NewLine"); hook_slot(0x5e082bfc, 0x5e02de4c, h_dstr, &o_dstr, "BALDebugStr");
    hook_slot(0x5e08211c, 0x5e01ca74, hk_GetStartupDiskFromPrefs, &orig_GetStartupDiskFromPrefs, "BALDiskGetStartupDiskFromPrefs");
    hook_slot(0x5e0828ac, 0x5e053980, hk_ShutDown, &orig_ShutDown, "BALShutDown");
    hook_slot(0x5e0828b0, 0x5e0538f0, hk_ReStart, &orig_ReStart, "BALReStart");
    hook_slot(0x5e0828b8, 0x5e0539d8, hk_EnablerVersionCheck, &orig_EnablerVersionCheck, "BALEnablerVersionCheck");
    hook_slot(0x5e0828bc, 0x5e053a1c, hk_ReportMiscError, &orig_ReportMiscError, "BALReportMiscError");
    hook_slot(0x5e082738, 0x5e04ceb8, hk_VDGetBase, &orig_VDGetBase, "BALVDStatusGetBaseAddr");
    hook_slot(0x5e082810, 0x5e04d558, hk_VIGetBase, &orig_VIGetBase, "BALVIStatusGetBaseAddr");
}


static int bal_log_limit = 3;
/* bal_window: log the next N BAL calls whatever the limit (set after ICGetSeed with CLASSICUS_IC_WINDOW=N) */
#include "bal_trace.h"
static void classicus_trace_bal(void)
{
    int i, ok = 0; const char *l = cfg_get("CLASSICUS_BAL_LOG");
    if (!l || atoi(l) <= 0) return;
    bal_log_limit = atoi(l) > 0 ? atoi(l) : 3;
    for (i = 0; i < BAL_N; i++) {
        bal_fn *p = (bal_fn *)bal_tab[i].slot;
        if (*p == (bal_fn)bal_tab[i].fn) { bal_orig[i] = *p; *p = (bal_fn)bal_tramp[i]; ok++; }
        else if (*p) { bal_orig[i] = *p; *p = (bal_fn)bal_tramp[i]; ok++; } /* already hooked by classicus_hook_bal: chain */
    }
    fprintf(stderr, "[classicus] BAL tracing on %d/%d slots, limit %d\n", ok, BAL_N, bal_log_limit);
}


#include <pthread.h>
/* Every CLASSICUS_BAL_SUMMARY seconds, print the BAL slots called since the last summary. */
static void *bal_summary_thread(void *arg)
{
    int secs = (int)(long)arg, i, last[BAL_N], t = 0;
    for (i = 0; i < BAL_N; i++) last[i] = 0;
    for (;;) {
        char line[4096]; int n = 0;
        sleep(secs); t += secs;
        n += snprintf(line + n, sizeof line - n, "[sum t=%ds]", t);
        for (i = 0; i < BAL_N && n < (int)sizeof line - 80; i++)
            if (bal_count[i] != last[i]) { n += snprintf(line + n, sizeof line - n, " %s:%d", bal_tab[i].name + 3, bal_count[i] - last[i]); last[i] = bal_count[i]; }
        fprintf(stderr, "%s\n", line);
    }
    return 0;
}
static void classicus_start_summary(void)
{
    pthread_t th; const char *s = cfg_get("CLASSICUS_BAL_SUMMARY");
    if (s && atoi(s) > 0) pthread_create(&th, 0, bal_summary_thread, (void *)(long)atoi(s));
}

/* TBE must be an application that can come to the front (Classic windows, Classic's own menu bar), but 10.4 shows no Dock
   icon for it. LaunchServices' "UIElement" type is exactly that; if it can't be set, use the ordinary foreground type. */
static void cl_become_app(ProcessSerialNumber *psn)
{
    const char *v = cfg_get("CLASSICUS_UIELEMENT"); long e = -1; void *h;
    if (!v || atoi(v)) {
        h = dlopen("/System/Library/Frameworks/CoreServices.framework/CoreServices", RTLD_LAZY);
        const void *(*cur)(void) = h ? (const void *(*)(void))dlsym(h, "_LSGetCurrentApplicationASN") : 0;
        long (*set)(int, const void *, CFStringRef, CFTypeRef, CFDictionaryRef *) = h ? dlsym(h, "_LSSetApplicationInformationItem") : 0;
        const void *asn = cur ? cur() : 0;
        if (asn && set) e = set(-2, asn, CFSTR("ApplicationType"), CFSTR("UIElement"), 0);
        fprintf(stderr, "[classicus] application type UIElement (asn %p) = %ld\n", asn, e);
    }
    if (e) fprintf(stderr, "[classicus] TransformProcessType(foreground) = %d\n", (int)TransformProcessType(psn, kProcessTransformToForegroundApplication));
}
__attribute__((constructor)) static void classicus_tbeshim_init(void)
{
    const char *lf = cfg_get("CLASSICUS_LOG");
    if (lf && *lf) { int fd; struct stat sb; cl_as_user(); fd = open(lf, O_WRONLY | O_CREAT | O_TRUNC | O_APPEND | O_NOFOLLOW, 0644); cl_as_root();
        if (fd >= 0) { if (!fstat(fd, &sb) && S_ISREG(sb.st_mode)) dup2(fd, 2); if (fd > 2) close(fd); }
        setvbuf(stderr, NULL, _IOLBF, 0); }
    fprintf(stderr, "[classicus] tbeshim loaded in pid %d (uid %d euid %d)\n", getpid(), getuid(), geteuid());
    const char *w = cfg_get("CLASSICUS_WAIT");
    if (w) { fprintf(stderr, "[classicus] pid %d waiting %ss\n", getpid(), w); sleep(atoi(w)); }
    ProcessSerialNumber psn = {0, 0};
    OSErr e = 1;
    { extern char ***_NSGetArgv(void); extern int *_NSGetArgc(void); int i, lsl = 0;
      for (i = 1; i < *_NSGetArgc(); i++) if (!strncmp((*_NSGetArgv())[i], "-psn_", 5)) lsl = 1;
      /* Only check in with LaunchServices ourselves when not launched by it (Classicus launcher / tests). */
      if (!lsl) {
          e = GetCurrentProcess(&psn);
          /* Make TBE a foreground application so Classic windows can be activated (Dock icon, menu bar). */
          if (!e && (!cfg_get("CLASSICUS_FOREGROUND") || atoi(cfg_get("CLASSICUS_FOREGROUND"))))
              cl_become_app(&psn);
      } else fprintf(stderr, "[classicus] launched by LaunchServices (%s)\n", (*_NSGetArgv())[1]); }
    classicus_rebind();
    classicus_hook_bal();
    classicus_trace_bal();
    classicus_start_summary();
    classicus_start_launcher();
    classicus_start_synth();
    fprintf(stderr, "[classicus] GetCurrentProcess err=%d psn=%lu.%lu\n", e,
            (unsigned long)psn.highLongOfPSN, (unsigned long)psn.lowLongOfPSN);
}

/* ---- default printer ----
   TBE makes the default printer the chosen one in Mac OS 9; without one, applications say "use the Chooser to select a
   printer". 10.4 always has a default. 10.5's usual setting is "Last Printer Used", and then there may be none: take the
   printer used last (as the Print dialog does), or the first one of this Mac. */
static CFStringRef cl_fallback_printer(void)     /* its ID (retained), or NULL if there is a real default printer */
{
    CFArrayRef l = NULL, used; CFStringRef first = NULL, pick = NULL; CFIndex i, j, n; int real = 0;
    if (PMServerCreatePrinterList(NULL, &l) || !l) return NULL;
    n = CFArrayGetCount(l);
    CFPreferencesAppSynchronize(CFSTR("org.cups.PrintingPrefs"));
    used = CFPreferencesCopyAppValue(CFSTR("LastUsedPrinters"), CFSTR("org.cups.PrintingPrefs"));
    if (used && CFGetTypeID(used) != CFArrayGetTypeID()) { CFRelease(used); used = NULL; }
    for (i = 0; i < n; i++) {
        PMPrinter p = (PMPrinter)CFArrayGetValueAtIndex(l, i); Boolean remote = 0, fax = 0; CFStringRef id = PMPrinterGetID(p);
        if (PMPrinterIsDefault(p)) real = 1;
        PMPrinterIsRemote(p, &remote); PMPrinterIsFax(p, &fax);
        if (!id || remote || fax) continue;       /* TBE doesn't offer these to Mac OS 9 */
        if (!first) first = id;
        for (j = 0; used && !pick && j < CFArrayGetCount(used); j++) {
            CFDictionaryRef d = CFArrayGetValueAtIndex(used, j); CFTypeRef u;
            if (CFGetTypeID(d) == CFDictionaryGetTypeID() && (u = CFDictionaryGetValue(d, CFSTR("PrinterID"))) && CFEqual(u, id)) pick = id;
        }
    }
    if (!pick) pick = first;
    if (real) pick = NULL;
    if (pick) CFRetain(pick);
    if (used) CFRelease(used);
    CFRelease(l);
    return pick;
}
static Boolean cl_PMPrinterIsDefault(PMPrinter p)
{
    Boolean d = PMPrinterIsDefault(p); CFStringRef f, id;
    if (!d && (f = cl_fallback_printer())) {
        id = PMPrinterGetID(p); d = id && CFEqual(id, f); CFRelease(f);
        if (d) fprintf(stderr, "[classicus] no default printer; Mac OS 9 gets the last one used, or the first\n");
    }
    return d;
}
DYLD_INTERPOSE(cl_PMPrinterIsDefault, PMPrinterIsDefault)
