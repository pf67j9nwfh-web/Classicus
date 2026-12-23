#include <sys/param.h>
#include <sys/sysctl.h>
#include <objc/objc.h>
#include <objc/objc-class.h>
/* Classicus LaunchServices shim: makes Mac OS 9 applications and documents open in Classic again,
   the way they did on Mac OS X 10.4.
   On 10.5 every LSOpen* call for an item that needs Classic fails with kLSNoClassicEnvironmentErr (-10828) and the
   Finder shows "You can't open the application ... because the Classic environment is no longer supported."
   This library is loaded into patched copies of loginwindow, Finder, Dock and others (LC_LOAD_WEAK_DYLIB: they still
   start when it is missing; see installer/classicus-setup). It rebinds their LSOpen* imports (and those of the frameworks they load, except
   LaunchServices itself); when the real call returns -10828 the items are handed to Classicus.app instead, which
   starts Classic if needed and opens them in Mac OS 9. Every other call is passed through untouched.
   Create /Library/Classicus/ls.off (or set CLASSICUS_LS_OFF=1) to disable it; log: /tmp/classicus_ls.log
   when /tmp/classicus_ls.debug exists. */
#include <Carbon/Carbon.h>
#include <ApplicationServices/ApplicationServices.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <mach-o/nlist.h>

#define CLASSICUS_APP "/Applications/Classicus.app"
#define ERR_NO_CLASSIC (-10828)

/* loginwindow and anything else that runs as root never trusts file names in /tmp */
static int ls_rootp(void) { static int v = -1; if (v < 0) v = getuid() == 0 || geteuid() == 0; return v; }
static int ls_dbg(void) { static int v = -1; if (v < 0) v = access(ls_rootp() ? "/Library/Classicus/ls.debug" : "/tmp/classicus_ls.debug", F_OK) == 0; return v; }
static void ls_logf(const char *fmt, ...)
{
    static FILE *f; va_list ap;
    if (!ls_dbg()) return;
    if (!f) { f = fopen(ls_rootp() ? "/var/log/classicus_ls.log" : "/tmp/classicus_ls.log", "a"); if (!f) return; setvbuf(f, 0, _IOLBF, 0); }
    va_start(ap, fmt); fprintf(f, "[%d %s] ", getpid(), getprogname()); vfprintf(f, fmt, ap); va_end(ap);
}
static int ls_off(void)
{
    static int v = -1;
    if (v < 0) v = (getenv("CLASSICUS_LS_OFF") != 0) || access("/Library/Classicus/ls.off", F_OK) == 0;
    return v;
}
static void *ls_real(const char *name)
{
    static void *h;
    if (!h) h = dlopen("/System/Library/Frameworks/ApplicationServices.framework/ApplicationServices", RTLD_LAZY | RTLD_GLOBAL);
    return h ? dlsym(h, name) : 0;
}
#define REAL(type, name) static type r_; if (!r_) r_ = (type)ls_real(#name)

/* Hand a list of URLs to Classicus (it opens Mac OS 9 applications and documents in Classic). */
static OSStatus ls_forward(CFArrayRef urls, CFURLRef app)
{
    typedef OSStatus (*fn)(const LSLaunchURLSpec *, CFURLRef *);
    REAL(fn, LSOpenFromURLSpec);
    CFURLRef classicus = CFURLCreateWithFileSystemPath(0, CFSTR(CLASSICUS_APP), kCFURLPOSIXPathStyle, true);
    CFMutableArrayRef items = CFArrayCreateMutable(0, 0, &kCFTypeArrayCallBacks);
    LSLaunchURLSpec sp; OSStatus e;
    /* "Open With" a Mac OS 9 application: Classicus gets the application first and then the documents, which it
       sends to that application; with no application Mac OS 9 picks one by each document's creator */
    if (app) CFArrayAppendValue(items, app);
    if (urls) CFArrayAppendArray(items, urls, CFRangeMake(0, CFArrayGetCount(urls)));
    memset(&sp, 0, sizeof sp);
    sp.appURL = classicus; sp.itemURLs = items; sp.launchFlags = kLSLaunchDefaults;
    e = r_ ? r_(&sp, 0) : -1;
    if (ls_dbg()) { CFIndex i; for (i = 0; i < CFArrayGetCount(items); i++) { char p[1024] = "";
        CFURLGetFileSystemRepresentation(CFArrayGetValueAtIndex(items, i), true, (UInt8 *)p, sizeof p); ls_logf("  -> Classicus: %s\n", p); }
        ls_logf("forward = %ld\n", (long)e); }
    CFRelease(items); CFRelease(classicus);
    return e;
}
static CFURLRef ls_url_from_ref(const FSRef *r) { return r ? CFURLCreateFromFSRef(0, r) : 0; }
static CFArrayRef ls_urls_from_refs(const FSRef *refs, CFIndex n)
{
    CFMutableArrayRef a = CFArrayCreateMutable(0, 0, &kCFTypeArrayCallBacks); CFIndex i;
    for (i = 0; refs && i < n; i++) { CFURLRef u = ls_url_from_ref(&refs[i]); if (u) { CFArrayAppendValue(a, u); CFRelease(u); } }
    return a;
}
static void ls_classicus_ref(FSRef *out) { if (out) FSPathMakeRef((const UInt8 *)CLASSICUS_APP, out, 0); }

static OSStatus h_LSOpenFSRef(const FSRef *item, FSRef *out)
{
    typedef OSStatus (*fn)(const FSRef *, FSRef *); REAL(fn, LSOpenFSRef);
    OSStatus e = r_(item, out);
    if (e == ERR_NO_CLASSIC && !ls_off()) { CFArrayRef a = ls_urls_from_refs(item, 1); ls_logf("LSOpenFSRef\n");
        e = ls_forward(a, 0); CFRelease(a); if (!e) ls_classicus_ref(out); }
    return e;
}
static OSStatus h_LSOpenCFURLRef(CFURLRef url, CFURLRef *out)
{
    typedef OSStatus (*fn)(CFURLRef, CFURLRef *); REAL(fn, LSOpenCFURLRef);
    OSStatus e = r_(url, out);
    if (e == ERR_NO_CLASSIC && !ls_off() && url) { CFArrayRef a = CFArrayCreate(0, (const void **)&url, 1, &kCFTypeArrayCallBacks);
        ls_logf("LSOpenCFURLRef\n"); e = ls_forward(a, 0); CFRelease(a);
        if (!e && out) *out = CFURLCreateWithFileSystemPath(0, CFSTR(CLASSICUS_APP), kCFURLPOSIXPathStyle, true); }
    return e;
}
static OSStatus h_LSOpenFromRefSpec(const LSLaunchFSRefSpec *sp, FSRef *out)
{
    typedef OSStatus (*fn)(const LSLaunchFSRefSpec *, FSRef *); REAL(fn, LSOpenFromRefSpec);
    OSStatus e = r_(sp, out);
    if (e == ERR_NO_CLASSIC && !ls_off() && sp) { CFArrayRef a = ls_urls_from_refs(sp->itemRefs, sp->numDocs);
        CFURLRef app = ls_url_from_ref(sp->appRef); ls_logf("LSOpenFromRefSpec\n");
        e = ls_forward(a, app); CFRelease(a); if (app) CFRelease(app); if (!e) ls_classicus_ref(out); }
    return e;
}
static OSStatus h_LSOpenFromURLSpec(const LSLaunchURLSpec *sp, CFURLRef *out)
{
    typedef OSStatus (*fn)(const LSLaunchURLSpec *, CFURLRef *); REAL(fn, LSOpenFromURLSpec);
    OSStatus e = r_(sp, out);
    if (e == ERR_NO_CLASSIC && !ls_off() && sp) { ls_logf("LSOpenFromURLSpec\n"); e = ls_forward(sp->itemURLs, sp->appURL);
        if (!e && out) *out = CFURLCreateWithFileSystemPath(0, CFSTR(CLASSICUS_APP), kCFURLPOSIXPathStyle, true); }
    return e;
}
static OSStatus h_LSOpenItemsWithRole(const FSRef *items, CFIndex n, LSRolesMask role, const AEKeyDesc *ae,
                                      const LSApplicationParameters *ap, ProcessSerialNumber *psns, CFIndex maxpsn)
{
    typedef OSStatus (*fn)(const FSRef *, CFIndex, LSRolesMask, const AEKeyDesc *, const LSApplicationParameters *, ProcessSerialNumber *, CFIndex);
    REAL(fn, LSOpenItemsWithRole);
    OSStatus e = r_(items, n, role, ae, ap, psns, maxpsn);
    if (e == ERR_NO_CLASSIC && !ls_off()) { CFArrayRef a = ls_urls_from_refs(items, n);
        CFURLRef app = ap ? ls_url_from_ref(ap->application) : 0; ls_logf("LSOpenItemsWithRole n=%ld\n", (long)n);
        e = ls_forward(a, app); CFRelease(a); if (app) CFRelease(app);
        if (!e && psns && maxpsn > 0) memset(psns, 0, sizeof *psns * maxpsn); }
    return e;
}
static OSStatus h_LSOpenURLsWithRole(CFArrayRef urls, LSRolesMask role, const AEKeyDesc *ae,
                                     const LSApplicationParameters *ap, ProcessSerialNumber *psns, CFIndex maxpsn)
{
    typedef OSStatus (*fn)(CFArrayRef, LSRolesMask, const AEKeyDesc *, const LSApplicationParameters *, ProcessSerialNumber *, CFIndex);
    REAL(fn, LSOpenURLsWithRole);
    OSStatus e = r_(urls, role, ae, ap, psns, maxpsn);
    if (e == ERR_NO_CLASSIC && !ls_off()) { CFURLRef app = ap ? ls_url_from_ref(ap->application) : 0;
        ls_logf("LSOpenURLsWithRole\n"); e = ls_forward(urls, app); if (app) CFRelease(app);
        if (!e && psns && maxpsn > 0) memset(psns, 0, sizeof *psns * maxpsn); }
    return e;
}
static OSStatus h_LSOpenApplication(const LSApplicationParameters *ap, ProcessSerialNumber *psn)
{
    typedef OSStatus (*fn)(const LSApplicationParameters *, ProcessSerialNumber *); REAL(fn, LSOpenApplication);
    OSStatus e = r_(ap, psn);
    if (e == ERR_NO_CLASSIC && !ls_off() && ap) { CFURLRef app = ls_url_from_ref(ap->application); ls_logf("LSOpenApplication\n");
        e = ls_forward(0, app); if (app) CFRelease(app); if (!e && psn) memset(psn, 0, sizeof *psn); }
    return e;
}

struct ls_rebind { const char *name; void *repl; };
static struct ls_rebind ls_rb[] = {
    { "_LSOpenFSRef", h_LSOpenFSRef },
    { "_LSOpenCFURLRef", h_LSOpenCFURLRef },
    { "_LSOpenFromRefSpec", h_LSOpenFromRefSpec },
    { "_LSOpenFromURLSpec", h_LSOpenFromURLSpec },
    { "_LSOpenItemsWithRole", h_LSOpenItemsWithRole },
    { "_LSOpenURLsWithRole", h_LSOpenURLsWithRole },
    { "_LSOpenApplication", h_LSOpenApplication },
};

/* 10.5's IconServices (in LaunchServices) lays the "unsupported" badge ('ubdg', a crossed circle) over the icon of every
   application it can't open, Mac OS 9 ones included. They open now, so leave the badge off. At the only place that adds
   it, r28 holds the item's FSCatalogInfo; folders (packages, e.g. an Intel-only application) keep the badge. */
static long (*ls_real_addicon)(OSType, long, void *);
static __attribute__((noinline)) long h_ISAddSystemIconToImage(OSType type, long flags, void *image)
{
    const FSCatalogInfo *ci;
    __asm__ volatile ("mr %0,r28" : "=r" (ci));
    if (type == 'ubdg' && ci && !(ci->nodeFlags & kFSNodeIsDirectoryMask)) { ls_logf("no badge for '%.4s'\n", (const char *)ci->finderInfo); return 0; }
    return ls_real_addicon(type, flags, image);
}

/* ---- Carbon applications ----
   Cocoa applications get this library from the input manager. Carbon ones don't load input managers, so whoever starts
   them (Finder, Dock, loginwindow for login items, any hooked application, through LaunchServices) adds it to that one process's environment. Only for
   PowerPC programs without a 64-bit part that link Carbon and not AppKit, and only while the library exists, so an
   uninstalled Classicus can't keep anything from starting. The library removes the variable again (ls_init). */
#include <fcntl.h>
#include <sys/stat.h>
#include <mach-o/fat.h>
#include <mach/machine.h>
#define LS_LIB "/Library/Classicus/libclassicus_ls.dylib"
#define LS_INSERT "DYLD_INSERT_LIBRARIES="
#define MAX_ENV 1000
/* runs in a forked child too: system calls and static buffers only */
static int ls_is_carbon(const char *path)
{
    static union { char c[32768]; struct fat_header fat; struct mach_header mh; } u; struct stat st; int fd, n, r = 0; uint32_t i, off = 0;
    if (!path || stat(path, &st) || (st.st_mode & (S_ISUID | S_ISGID)) || access(LS_LIB, R_OK) || strstr(path, "/Classic Startup.app/") || strstr(path, "/Classicus.app/")) return 0;
    if ((fd = open(path, O_RDONLY)) < 0) return 0;
    n = read(fd, u.c, sizeof u.c);
    if (n > (int)sizeof(struct mach_header) && u.fat.magic == FAT_MAGIC) {
        const struct fat_arch *fa = (const struct fat_arch *)(&u.fat + 1); int ppc64 = 0;
        for (i = 0; i < u.fat.nfat_arch && i < 16; i++) { if (fa[i].cputype == CPU_TYPE_POWERPC64) ppc64 = 1; else if (fa[i].cputype == CPU_TYPE_POWERPC) off = fa[i].offset; }
        if (ppc64 || !off) { close(fd); return 0; }
        n = pread(fd, u.c, sizeof u.c, off);
    }
    close(fd);
    if (n > (int)sizeof(struct mach_header) && u.mh.magic == MH_MAGIC && u.mh.cputype == CPU_TYPE_POWERPC && u.mh.filetype == MH_EXECUTE && u.mh.sizeofcmds < sizeof u.c - 64) {
        const char *p = (const char *)(&u.mh + 1), *end = p + u.mh.sizeofcmds;
        for (i = 0; i < u.mh.ncmds && p + 8 <= end; i++) {
            const struct load_command *lc = (const struct load_command *)p;
            if (lc->cmdsize < 8 || p + lc->cmdsize > end) return 0;
            if (lc->cmd == LC_LOAD_DYLIB || lc->cmd == (0x18 | LC_REQ_DYLD)) {
                const char *nm = p + ((const struct dylib_command *)lc)->dylib.name.offset;
                if (strstr(nm, "/AppKit.framework/") || strstr(nm, "/Cocoa.framework/")) return 0;
                if (strstr(nm, "/Carbon.framework/") || strstr(nm, "/ApplicationServices.framework/")) r = 1;
            }
            p += lc->cmdsize;
        }
    }
    return r;
}
/* env plus the variable, or env itself when it already has one */
static char *const *ls_env_with_lib(char *const *env)
{
    static char *nenv[MAX_ENV + 2]; int i, n = 0;
    for (i = 0; env && env[i]; i++) { if (!strncmp(env[i], LS_INSERT, sizeof LS_INSERT - 1) || n >= MAX_ENV) return env; nenv[n++] = env[i]; }
    nenv[n++] = LS_INSERT LS_LIB; nenv[n] = 0;
    return nenv;
}
static int h_execve(const char *path, char *const argv[], char *const env[])
{ ls_logf("exec %s: carbon %d\n", path, ls_is_carbon(path)); return execve(path, argv, ls_is_carbon(path) ? ls_env_with_lib(env) : env); }
struct ls_spawn_attr { uint64_t flags; const char *path, *dir; char *const *env; };   /* the start of launchd's spawn_via_launchd_attr */
static pid_t (*ls_spawn)(const char *, char *const *, const void *, int);   /* 10.5's libSystem only */
static pid_t h_spawn_via_launchd(const char *label, char *const *argv, const void *attrs, int version)
{
    const struct ls_spawn_attr *a = attrs; const char *path = a && a->path ? a->path : (argv ? argv[0] : 0);
    ls_logf("spawn %s: carbon %d, version %d\n", path ? path : "", ls_is_carbon(path), version);
    if (a && ls_is_carbon(path)) {
        long copy[32]; pid_t p; struct ls_spawn_attr *n = (struct ls_spawn_attr *)copy;   /* the caller's struct is larger than ours: copy generously */
        memcpy(copy, attrs, 64); n->env = ls_env_with_lib(a->env);
        p = ls_spawn(label, argv, copy, version);
        ls_logf("started %s with the library = %d\n", path, (int)p);
        if (p > 1) return p;
    }
    return ls_spawn(label, argv, attrs, version);
}
static struct ls_rebind ls_rb_svc[] = { { "__ISAddSystemIconToImage", h_ISAddSystemIconToImage }, { "_execve", h_execve },
    { "__spawn_via_launchd", h_spawn_via_launchd } };

/* CFM (PEF) Carbon applications: CarbonCore looks their imports up by name; hand out our versions */
static void *ls_swap(void *addr)
{
    unsigned i; static void *real[sizeof ls_rb / sizeof *ls_rb]; static int init;
    if (!addr) return addr;
    if (!init) { for (i = 0; i < sizeof ls_rb / sizeof *ls_rb; i++) real[i] = ls_real(ls_rb[i].name + 1); init = 1; }
    for (i = 0; i < sizeof ls_rb / sizeof *ls_rb; i++) if (real[i] == addr) { ls_logf("CFM import %s\n", ls_rb[i].name + 1); return ls_rb[i].repl; }
    return addr;
}
static void *h_dlsym(void *h, const char *n) { return ls_swap(dlsym(h, n)); }
static void *h_NSAddressOfSymbol(NSSymbol y) { return ls_swap(NSAddressOfSymbol(y)); }
static struct ls_rebind ls_rb_cfm[] = { { "_dlsym", h_dlsym }, { "_NSAddressOfSymbol", h_NSAddressOfSymbol } };

static unsigned ls_rebind_image(const struct mach_header *mh, intptr_t slide, const struct ls_rebind *tab, unsigned ntab)
{
    const struct load_command *lc = (const struct load_command *)(mh + 1);
    const struct symtab_command *st = 0; const struct dysymtab_command *dy = 0;
    const struct segment_command *linkedit = 0, *segs[16]; int nseg = 0, s; uint32_t i, j, done = 0;
    for (i = 0; i < mh->ncmds; i++, lc = (const struct load_command *)((const char *)lc + lc->cmdsize)) {
        if (lc->cmd == LC_SYMTAB) st = (const struct symtab_command *)lc;
        else if (lc->cmd == LC_DYSYMTAB) dy = (const struct dysymtab_command *)lc;
        else if (lc->cmd == LC_SEGMENT) { const struct segment_command *sc = (const struct segment_command *)lc;
            if (!strcmp(sc->segname, "__LINKEDIT")) linkedit = sc; else if (nseg < 16) segs[nseg++] = sc; }
    }
    if (!st || !dy || !linkedit || !dy->nindirectsyms) return 0;
    {
        const char *base = (const char *)(linkedit->vmaddr + slide - linkedit->fileoff);
        const struct nlist *syms = (const struct nlist *)(base + st->symoff);
        const char *strs = base + st->stroff;
        const uint32_t *ind = (const uint32_t *)(base + dy->indirectsymoff);
        for (s = 0; s < nseg; s++) {
            const struct section *sec = (const struct section *)(segs[s] + 1);
            for (j = 0; j < segs[s]->nsects; j++, sec++) {
                uint32_t type = sec->flags & SECTION_TYPE, k, n, r; void **ptrs;
                if (type != S_LAZY_SYMBOL_POINTERS && type != S_NON_LAZY_SYMBOL_POINTERS) continue;
                ptrs = (void **)(sec->addr + slide); n = sec->size / sizeof(void *);
                for (k = 0; k < n; k++) {
                    uint32_t si = ind[sec->reserved1 + k]; const char *nm;
                    if (si & (INDIRECT_SYMBOL_LOCAL | INDIRECT_SYMBOL_ABS)) continue;
                    nm = strs + syms[si].n_un.n_strx;
                    if (nm[0] != '_') continue;
                    for (r = 0; r < ntab; r++) if (!strcmp(nm, tab[r].name)) { ptrs[k] = tab[r].repl; done++; }
                }
            }
        }
    }
    return done;
}
static void ls_add_image(const struct mach_header *mh, intptr_t slide)
{
    Dl_info di; unsigned n;
    if (mh->magic != MH_MAGIC || !dladdr(mh, &di) || !di.dli_fname) return;
    /* never the LSOpen* calls inside LaunchServices itself or this library; LaunchServices only gets the icon hook */
    if (strstr(di.dli_fname, "LaunchServices.framework/")) {
        int keep = access("/Library/Classicus/badge.keep", F_OK) == 0;
        ls_real_addicon = dlsym(RTLD_DEFAULT, "_ISAddSystemIconToImage"); ls_spawn = dlsym(RTLD_DEFAULT, "_spawn_via_launchd");
        if (!ls_real_addicon || !ls_spawn) { ls_logf("LaunchServices left alone\n"); return; }
        n = ls_rebind_image(mh, slide, ls_rb_svc + keep, sizeof ls_rb_svc / sizeof *ls_rb_svc - keep); ls_logf("LaunchServices hooks: %u\n", n); return;
    }
    if ( strstr(di.dli_fname, "libclassicus_ls")) return;
    if (strstr(di.dli_fname, "/CarbonCore.framework/") && !strcmp(getprogname(), "LaunchCFMApp")) { n = ls_rebind_image(mh, slide, ls_rb_cfm, 2); ls_logf("CFM hook: %u\n", n); return; }
    n = ls_rebind_image(mh, slide, ls_rb, sizeof ls_rb / sizeof *ls_rb);
    if (n) ls_logf("rebound %u in %s\n", n, di.dli_fname);
}
/* SystemUIServer follows drags across the menu bar even where another program's window covers it (that is how one gets
   from the File menu to the clock's). With Mac OS 9's menu bar in front, a menu pulled down there opened the menu extras
   hidden behind it as well. 10.4's Classic told SystemUIServer that the menu bar was gone; 10.5 has no such message. */
static int ls_classic_front(void)
{
    static pid_t last; static int is; ProcessSerialNumber f; pid_t pid = 0;
    if (GetFrontProcess(&f) || GetProcessPID(&f, &pid)) return 0;
    if (pid != last) {
        struct kinfo_proc k; size_t l = sizeof k; int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_PID, pid };
        is = !sysctl(mib, 4, &k, &l, 0, 0) && l == sizeof k && !strncmp(k.kp_proc.p_comm, "TruBlueEnvironme", MAXCOMLEN); last = pid;
    }
    return is;
}
struct ls_pt { float x, y; };
static void (*ls_real_moved)(id, SEL, struct ls_pt);
static void h_moved(id me, SEL c, struct ls_pt p) { if (!ls_classic_front()) ls_real_moved(me, c, p); }
static void ls_menubar_timer(CFRunLoopTimerRef t, void *info)
{
    id (*look)(const char *) = dlsym(RTLD_DEFAULT, "objc_lookUpClass"); SEL (*reg)(const char *) = dlsym(RTLD_DEFAULT, "sel_registerName");
    Method (*get)(Class, SEL) = dlsym(RTLD_DEFAULT, "class_getInstanceMethod"), m; Class c;
    c = look && reg && get ? (Class)look("NSMenuToolbar") : 0; m = c ? get(c, reg("mouseMovedWhileTrackingMenu:")) : 0;
    ls_logf("menu bar hook: class %p method %p %s\n", c, m, m ? m->method_types : "");
    if (m && !ls_real_moved && !strcmp(m->method_types, "v16@0:4{_NSPoint=ff}8")) { ls_real_moved = (void *)m->method_imp; m->method_imp = (IMP)h_moved; }
}
__attribute__((constructor)) static void ls_init(void)
{
    SInt32 g = 0; const char *ins = getenv("DYLD_INSERT_LIBRARIES");
    if (ins && !strcmp(ins, LS_LIB)) unsetenv("DYLD_INSERT_LIBRARIES");   /* not for whatever this application starts */
    Gestalt(gestaltSystemVersion, &g);
    if (g < 0x1050 || ls_off()) return;      /* 10.4 still has Classic in LaunchServices */
    _dyld_register_func_for_add_image(ls_add_image);
    if (!strcmp(getprogname(), "SystemUIServer")) {
        CFRunLoopTimerRef t = CFRunLoopTimerCreate(0, CFAbsoluteTimeGetCurrent() + 1, 0, 0, 0, ls_menubar_timer, 0);
        CFRunLoopAddTimer(CFRunLoopGetMain(), t, kCFRunLoopDefaultMode); CFRelease(t);
    }
}
