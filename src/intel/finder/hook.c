/* Classicus Finder hook for Mac OS X 10.4 to 10.6 on Intel (64 and 32 bit, and PowerPC under Rosetta).

   Every LSOpen* call for an item that needs Classic fails with kLSNoClassicEnvironmentErr (-10828), and the Finder says that
   the Classic environment is no longer supported. This does what src/lsshim does on Leopard, without changing any file of
   Mac OS X: it is a scripting addition in the user's own Library, and classicus-hook (hookagent.c) sends the Finder, the Dock,
   SystemUIServer and the user's applications the Apple Event that makes them load it. It rebinds their LSOpen* imports and hands items that need Classic to
   Classicus.app. Everything else passes through untouched.
   Off switch: ~/Library/Application Support/Classicus/hook.off   Log (if hook.debug is there): /tmp/classicus-<uid>-hook.log */
#include <Carbon/Carbon.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <dlfcn.h>
#include <pwd.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <mach-o/nlist.h>
#include <sys/sysctl.h>
#include <mach/mach.h>
#include "../../compat104.h"
#define ERR_NO_CLASSIC (-10828)
#ifdef __LP64__
typedef struct mach_header_64 mh_t; typedef struct segment_command_64 seg_t; typedef struct section_64 sec_t; typedef struct nlist_64 nl_t;
#define SEG LC_SEGMENT_64
#define MAGIC MH_MAGIC_64
#else
typedef struct mach_header mh_t; typedef struct segment_command seg_t; typedef struct section sec_t; typedef struct nlist nl_t;
#define SEG LC_SEGMENT
#define MAGIC MH_MAGIC
#endif

static const char *support(const char *leaf)
{
    static char p[4][1024]; static int k; char *o = p[k++ & 3]; const char *h = getenv("HOME"); struct passwd *w;
    if (!h && (w = getpwuid(getuid()))) h = w->pw_dir;
    snprintf(o, 1024, "%s/Library/Application Support/Classicus/%s", h ? h : "", leaf); return o;
}
static int off(void) { return access(support("hook.off"), F_OK) == 0; }
static void logf_(const char *fmt, ...)
{
    static int on = -1; static FILE *f; va_list ap; char n[64];
    if (on < 0) on = access(support("hook.debug"), F_OK) == 0;
    if (!on) return;
    if (!f) { snprintf(n, sizeof n, "/tmp/classicus-%d-hook.log", (int)getuid()); f = fopen(n, "a"); if (!f) return; setvbuf(f, 0, _IOLBF, 0); }
    va_start(ap, fmt); fprintf(f, "[%d %s] ", getpid(), getprogname()); vfprintf(f, fmt, ap); va_end(ap);
}
/* where Classicus.app is: it writes its path down each time it runs */
static CFURLRef classicus(void)
{
    char b[1024] = ""; FILE *f = fopen(support("app-path"), "r"); CFURLRef u = 0; size_t n;
    if (f) { if (!fgets(b, sizeof b, f)) b[0] = 0; fclose(f); n = strlen(b); if (n && b[n - 1] == '\n') b[n - 1] = 0; }
    if (b[0] && access(b, F_OK) == 0) u = CFURLCreateFromFileSystemRepresentation(0, (UInt8 *)b, strlen(b), true);
    if (!u) LSFindApplicationForInfo(kLSUnknownCreator, CFSTR("net.classicus.Classicus"), 0, 0, &u);
    return u;
}
static OSStatus forward(CFArrayRef urls, CFURLRef app)
{
    CFURLRef c = classicus(); CFMutableArrayRef items; LSLaunchURLSpec sp; OSStatus e;
    if (!c) return ERR_NO_CLASSIC;
    items = CFArrayCreateMutable(0, 0, &kCFTypeArrayCallBacks);
    if (app) CFArrayAppendValue(items, app);     /* "Open With" a Mac OS 9 application: the application first, then the documents */
    if (urls) CFArrayAppendArray(items, urls, CFRangeMake(0, CFArrayGetCount(urls)));
    memset(&sp, 0, sizeof sp); sp.appURL = c; sp.itemURLs = items; sp.launchFlags = kLSLaunchDefaults;
    e = LSOpenFromURLSpec(&sp, 0);
    logf_("forward %ld item(s) = %ld\n", (long)CFArrayGetCount(items), (long)e);
    CFRelease(items); CFRelease(c);
    return e;
}
static CFArrayRef from_refs(const FSRef *r, CFIndex n)
{
    CFMutableArrayRef a = CFArrayCreateMutable(0, 0, &kCFTypeArrayCallBacks); CFIndex i;
    for (i = 0; r && i < n; i++) { CFURLRef u = CFURLCreateFromFSRef(0, &r[i]); if (u) { CFArrayAppendValue(a, u); CFRelease(u); } }
    return a;
}
static void out_ref(FSRef *o) { CFURLRef c; if (o && (c = classicus())) { CFURLGetFSRef(c, o); CFRelease(c); } }
/* Does an item need Classic? LaunchServices marks applications that prefer Classic (0x100) and that it can't run (0x400000).
   Asking first matters: the Finder hears of a failed call by itself and shows its alert, whatever we make of the result. */
static int classic_app(const FSRef *r)
{
    LSItemInfoRecord i; memset(&i, 0, sizeof i);
    return r && LSCopyItemInfoForRef(r, kLSRequestAllFlags, &i) == noErr && (i.flags & kLSItemInfoIsApplication) && !(i.flags & kLSItemInfoIsContainer) && (i.flags & 0x100) && (i.flags & 0x400000);
}
static int classic_item(const FSRef *r)
{
    LSItemInfoRecord i; FSRef app, t = *r; Boolean dir, was; memset(&i, 0, sizeof i);
    if (FSResolveAliasFileWithMountFlags(&t, true, &dir, &was, kResolveAliasFileNoUI) || !was) t = *r;
    if (classic_app(&t)) return 1;
    if (LSCopyItemInfoForRef(&t, kLSRequestAllFlags, &i) || (i.flags & (kLSItemInfoIsApplication | kLSItemInfoIsContainer))) return 0;
    {   /* 10.6 no longer looks at the creator, and opens anything that looks like text in TextEdit. Up to 10.5 the creator's application
           came first for a document without a file name extension, so an old document opens in its old application. SimpleText's plain
           text is for TextEdit, as on 10.4. */
        FSCatalogInfo ci; OSType cr = 0, ty = 0; FSRef byc; HFSUniStr255 nm; int ext = 0, k; OSStatus got;
        if (!FSGetCatalogInfo(&t, kFSCatInfoFinderInfo, &ci, &nm, 0, 0)) { cr = ((FileInfo *)ci.finderInfo)->fileCreator; ty = ((FileInfo *)ci.finderInfo)->fileType;
            for (k = 1; k < nm.length; k++) if (nm.unicode[k] == '.' && nm.length - k <= 6 && k < nm.length - 1) ext = 1; }
        got = LSGetApplicationForItem(&t, kLSRolesAll, &app, 0);
        if (got == noErr && classic_app(&app)) return 1;
        if (got == noErr && (ext || (cr == 'ttxt' && (ty == 'TEXT' || ty == 'ttro')))) return 0;
        return cr && LSFindApplicationForInfo(cr, 0, 0, &byc, 0) == noErr && classic_app(&byc);
    }
}
static int classic_url(CFURLRef u) { FSRef r; return u && CFURLGetFSRef(u, &r) && classic_item(&r); }
/* sort the items: those for Classic go to Classicus, *rest gets the others. app: the application chosen for them, or 0 */
static int take(const FSRef *items, CFIndex n, const FSRef *app, FSRef **rest, CFIndex *nrest, OSStatus *e)
{
    CFArrayRef a; CFURLRef u; FSRef *mine; CFIndex i, m = 0;
    *rest = 0; *nrest = 0; *e = noErr;
    if (off()) return 0;
    if (app) {
        if (!classic_app(app)) return 0;
        a = from_refs(items, n); u = CFURLCreateFromFSRef(0, app); *e = forward(a, u); CFRelease(a); if (u) CFRelease(u);
        return *e != ERR_NO_CLASSIC;
    }
    if (!items || n <= 0 || !(mine = malloc(sizeof(FSRef) * n))) return 0;
    if (!(*rest = malloc(sizeof(FSRef) * n))) { free(mine); return 0; }
    for (i = 0; i < n; i++) if (classic_item(&items[i])) mine[m++] = items[i]; else (*rest)[(*nrest)++] = items[i];
    if (m) { a = from_refs(mine, m); *e = forward(a, 0); CFRelease(a); if (*e == ERR_NO_CLASSIC) m = 0; }
    free(mine); if (!m) { free(*rest); *rest = 0; }
    return m != 0;
}
static OSStatus h_LSOpenFSRef(const FSRef *item, FSRef *out)
{
    FSRef *rest; CFIndex nr; OSStatus e;
    if (item && take(item, 1, 0, &rest, &nr, &e)) { free(rest); if (!e) out_ref(out); return e; }
    return LSOpenFSRef(item, out);
}
static OSStatus h_LSOpenCFURLRef(CFURLRef url, CFURLRef *out)
{
    if (!off() && classic_url(url)) { CFArrayRef a = CFArrayCreate(0, (const void **)&url, 1, &kCFTypeArrayCallBacks); OSStatus e = forward(a, 0);
        CFRelease(a); if (e != ERR_NO_CLASSIC) { if (!e && out) *out = classicus(); return e; } }
    return LSOpenCFURLRef(url, out);
}
static OSStatus h_LSOpenFromRefSpec(const LSLaunchFSRefSpec *sp, FSRef *out)
{
    FSRef *rest; CFIndex nr; OSStatus e;
    if (sp && take(sp->itemRefs, sp->numDocs, sp->appRef, &rest, &nr, &e)) {
        logf_("LSOpenFromRefSpec: %d item(s), %ld for others = %ld\n", (int)sp->numDocs, (long)nr, (long)e);
        if (nr) { LSLaunchFSRefSpec s = *sp; s.itemRefs = rest; s.numDocs = nr; e = LSOpenFromRefSpec(&s, out); } else if (!e) out_ref(out);
        free(rest); return e;
    }
    return LSOpenFromRefSpec(sp, out);
}
static OSStatus h_LSOpenFromURLSpec(const LSLaunchURLSpec *sp, CFURLRef *out)
{
    if (!off() && sp) { FSRef r; OSStatus e = ERR_NO_CLASSIC; CFIndex i, n = sp->itemURLs ? CFArrayGetCount(sp->itemURLs) : 0;
        if (sp->appURL) { if (CFURLGetFSRef(sp->appURL, &r) && classic_app(&r)) e = forward(sp->itemURLs, sp->appURL); }
        else if (n) { for (i = 0; i < n && classic_url(CFArrayGetValueAtIndex(sp->itemURLs, i)); i++) ; if (i == n) e = forward(sp->itemURLs, 0); }
        if (e != ERR_NO_CLASSIC) { if (!e && out) *out = classicus(); return e; } }
    return LSOpenFromURLSpec(sp, out);
}
static OSStatus h_LSOpenItemsWithRole(const FSRef *items, CFIndex n, LSRolesMask role, const AEKeyDesc *ae, const LSApplicationParameters *ap, ProcessSerialNumber *psns, CFIndex max)
{
    FSRef *rest; CFIndex nr; OSStatus e;
    if (take(items, n, ap ? ap->application : 0, &rest, &nr, &e)) {
        logf_("LSOpenItemsWithRole: %ld item(s), %ld for others = %ld\n", (long)n, (long)nr, (long)e);
        if (nr) e = LSOpenItemsWithRole(rest, nr, role, ae, ap, psns, max); else if (!e && psns && max > 0) memset(psns, 0, sizeof *psns * max);
        free(rest); return e;
    }
    return LSOpenItemsWithRole(items, n, role, ae, ap, psns, max);
}
static OSStatus h_LSOpenURLsWithRole(CFArrayRef urls, LSRolesMask role, const AEKeyDesc *ae, const LSApplicationParameters *ap, ProcessSerialNumber *psns, CFIndex max)
{
    CFIndex i, n = urls ? CFArrayGetCount(urls) : 0; OSStatus e = ERR_NO_CLASSIC;
    if (!off()) {
        if (ap && ap->application) { if (classic_app(ap->application)) { CFURLRef u = CFURLCreateFromFSRef(0, ap->application); e = forward(urls, u); if (u) CFRelease(u); } }
        else if (n) { for (i = 0; i < n && classic_url(CFArrayGetValueAtIndex(urls, i)); i++) ; if (i == n) e = forward(urls, 0); }
        if (e != ERR_NO_CLASSIC) { logf_("LSOpenURLsWithRole = %ld\n", (long)e); if (!e && psns && max > 0) memset(psns, 0, sizeof *psns * max); return e; }
    }
    return LSOpenURLsWithRole(urls, role, ae, ap, psns, max);
}
static OSStatus h_LSOpenApplication(const LSApplicationParameters *ap, ProcessSerialNumber *psn)
{
    if (!off() && ap && ap->application && classic_app(ap->application)) { CFURLRef u = CFURLCreateFromFSRef(0, ap->application); OSStatus e = forward(0, u);
        if (u) CFRelease(u); logf_("LSOpenApplication = %ld\n", (long)e); if (e != ERR_NO_CLASSIC) { if (!e && psn) memset(psn, 0, sizeof *psn); return e; } }
    return LSOpenApplication(ap, psn);
}
/* IconServices (in LaunchServices) lays the "unsupported" badge ('ubdg', a crossed circle) over the icon of every application that
   can't run here, Mac OS 9 ones included. They open now, so leave it off. Where it is added, %r12 holds the item's FSCatalogInfo;
   folders (packages) keep the badge. */
#include <fcntl.h>
#include <sys/stat.h>
static unsigned u16(const unsigned char *p) { return p[0] << 8 | p[1]; }
static unsigned u32(const unsigned char *p) { return (unsigned)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
/* a resource fork in memory: the Resource Manager isn't for the threads that make icons */
struct fork { unsigned char *d; unsigned n, data, map, types; };
static int fork_open(struct fork *f, const char *path)
{
    char p[1100]; struct stat st; int fd; ssize_t n;
    snprintf(p, sizeof p, "%s/..namedfork/rsrc", path); f->d = 0;
    if ((fd = open(p, O_RDONLY)) < 0) return 0;
    if (!fstat(fd, &st) && st.st_size > 286 && st.st_size < 64 << 20 && (f->d = malloc(st.st_size))) {
        n = pread(fd, f->d, st.st_size, 0); f->n = n > 0 ? n : 0;
        if (f->n > 286) { f->data = u32(f->d); f->map = u32(f->d + 4); if (f->map < f->n && f->n - f->map >= 30) { f->types = f->map + u16(f->d + f->map + 24); if (f->types + 2 <= f->n) { close(fd); return 1; } } }
        free(f->d); f->d = 0;
    }
    close(fd); return 0;
}
/* the resource of this type with this ID (or, with id = -1<<16, the first one) */
static const unsigned char *res(const struct fork *f, OSType type, int id, unsigned *len)
{
    unsigned nt = (u16(f->d + f->types) + 1) & 0xffff, i, j;
    for (i = 0; i < nt; i++) { unsigned t = f->types + 2 + 8 * i, cnt, list;
        if (t + 8 > f->n) return 0;
        if (u32(f->d + t) != type) continue;
        cnt = u16(f->d + t + 4) + 1; list = f->types + u16(f->d + t + 6);
        for (j = 0; j < cnt; j++) { unsigned r = list + 12 * j, o;
            if (r + 12 > f->n) return 0;
            if (id != -65536 && (short)u16(f->d + r) != id) continue;
            o = f->data + (u32(f->d + r + 4) & 0xffffff);
            if (o + 4 > f->n || o + 4 + u32(f->d + o) > f->n) return 0;
            *len = u32(f->d + o); return f->d + o + 4; }
        return 0; }
    return 0;
}
/* the ID of the icon that an application gives to files of this type (BNDL -> FREF -> icon) */
static int icon_id(const struct fork *f, OSType type)
{
    unsigned n = 0, m, i, t, nt; const unsigned char *b = res(f, 'BNDL', -65536, &n), *p, *end, *fr; int local = -1;
    if (!b || n < 8) return -65536;
    end = b + n; nt = u16(b + 6) + 1;
    for (t = 0; t < 2; t++) for (p = b + 8, i = 0; i < nt && p + 6 <= end; i++) { OSType k = u32(p); unsigned c = u16(p + 4) + 1, j; p += 6;
        for (j = 0; j < c && p + 4 <= end; j++, p += 4) {
            if (!t && k == 'FREF' && local < 0 && (fr = res(f, 'FREF', (short)u16(p + 2), &m)) && m >= 6 && u32(fr) == type) local = u16(fr + 4);
            if (t && k == 'ICN#' && local >= 0 && (int)u16(p) == local) return (short)u16(p + 2); } }
    return -65536;
}
static int family(const char *path, OSType type, unsigned char **out, unsigned *size)
{
    static const OSType part[] = { 'ICN#', 'icl8', 'icl4', 'ics#', 'ics8', 'ics4' }; struct fork f; int id, k, ok = 0; unsigned n, total = 8; const unsigned char *r;
    if (!fork_open(&f, path)) return 0;
    if ((id = icon_id(&f, type)) != -65536) {
        if ((r = res(&f, 'icns', id, &n)) && n > 8 && (*out = malloc(n))) { memcpy(*out, r, n); *size = n; ok = 1; }
        else if ((*out = malloc(8 + 6 * 1040))) { unsigned char *w = *out + 8;
            for (k = 0; k < 6; k++) if ((r = res(&f, part[k], id, &n)) && n && n <= 1024) { OSType t = EndianU32_NtoB(part[k]); unsigned z = EndianU32_NtoB(n + 8);
                memcpy(w, &t, 4); memcpy(w + 4, &z, 4); memcpy(w + 8, r, n); w += n + 8; total += n + 8; ok = 1; }
            { OSType t = EndianU32_NtoB('icns'); unsigned z = EndianU32_NtoB(total); memcpy(*out, &t, 4); memcpy(*out + 4, &z, 4); } *size = total;
            if (!ok) free(*out); }
    }
    free(f.d); return ok;
}
static long (*addicon_real)(OSType, long, void *); static long (*addfamily)(const void *, long, long, void *);
/* 10.6 no longer gets the icons that a Mac OS 9 application gives itself and its documents from its BNDL. This does, where ISBuildBaseImage
   falls back to the generic application or document icon (type) for the item whose FSRef is at this address. */
static int own_icon(vm_address_t at, OSType type, long flags, void *image)
{
    FSRef ref; FSCatalogInfo ci; vm_size_t got = 0; char path[1024]; unsigned char *fam = 0; unsigned n = 0; OSType ft, cr; long e = -1;
    if (vm_read_overwrite(mach_task_self(), at, sizeof ref, (vm_address_t)&ref, &got) == KERN_SUCCESS && FSGetCatalogInfo(&ref, kFSCatInfoNodeFlags | kFSCatInfoFinderInfo, &ci, 0, 0, 0) == noErr
        && !(ci.nodeFlags & kFSNodeIsDirectoryMask)) {
        ft = ((FileInfo *)ci.finderInfo)->fileType; cr = ((FileInfo *)ci.finderInfo)->fileCreator;
        if (ft == 'APPL' || ft == 'APPC' || ft == 'APPD' || ft == 'appe') { if (FSRefMakePath(&ref, (UInt8 *)path, sizeof path) == noErr) family(path, ft, &fam, &n) || (ft != 'APPL' && family(path, 'APPL', &fam, &n)); }
        else if (type == 'docu' && ft && cr && cr != '????') { FSRef app;
            if (LSFindApplicationForInfo(cr, 0, 0, &app, 0) == noErr && FSRefMakePath(&app, (UInt8 *)path, sizeof path) == noErr) family(path, ft, &fam, &n); }
    }
    if (fam) { e = addfamily(fam, n, flags, image); free(fam); }
    return e == 0;
}
#ifdef __LP64__
/* the item is in %r14 (an FSRef) and %r13 (its FSCatalogInfo) */
__attribute__((used)) long hook_addicon(OSType type, long flags, void *image, const void *const *reg, const unsigned char *ret)
{
    if (type == 'ubdg') { char c[8]; vm_size_t got = 0;      /* reg[0]: %r12 there */
        if (vm_read_overwrite(mach_task_self(), (vm_address_t)reg[0], 8, (vm_address_t)c, &got) == KERN_SUCCESS && !(((const FSCatalogInfo *)c)->nodeFlags & kFSNodeIsDirectoryMask)) return 0; }
    else if ((type == 'APPL' || type == 'docu') && addfamily && ret[-10] == 0xbf && *(const OSType *)(ret - 9) == type) {   /* movl $type,%edi; call: only in that function */
        if (own_icon((vm_address_t)reg[2], type, flags, image)) return 0;
    }
    return addicon_real(type, flags, image);
}
extern void hook_addicon_entry(void);
__asm__(".text\n.globl _hook_addicon_entry\n_hook_addicon_entry:\n\tpushq %r15\n\tpushq %r14\n\tpushq %r13\n\tpushq %r12\n\tmovq %rsp,%rcx\n\tmovq 32(%rsp),%r8\n"
        "\tsubq $8,%rsp\n\tcall _hook_addicon\n\taddq $40,%rsp\n\tret\n");
static const struct rb_ { const char *name; void *repl; } icontab[] = { { "__ISAddSystemIconToImage", hook_addicon_entry } };
#elif defined __i386__
/* 'ubdg' is only added in GetImageForFSItem, whose fourth argument is the item's FSCatalogInfo. ISBuildBaseImage's first one is its FSRef. */
static __attribute__((noinline)) long h_addicon(OSType type, long flags, void *image)
{
    if (type == 'ubdg') { const char *fp = __builtin_frame_address(1); FSCatalogInfo ci; vm_address_t a = 0; vm_size_t got = 0; vm_offset_t d = 0; mach_msg_type_number_t n = 0;
        if (vm_read_overwrite(mach_task_self(), (vm_address_t)fp + 0x14, 4, (vm_address_t)&a, &got) == KERN_SUCCESS && a && vm_read(mach_task_self(), a, sizeof ci, &d, &n) == KERN_SUCCESS) {
            int dir = ((const FSCatalogInfo *)d)->nodeFlags & kFSNodeIsDirectoryMask; vm_deallocate(mach_task_self(), d, n); if (!dir) return 0; } }
    else if ((type == 'APPL' || type == 'docu') && addfamily) { const unsigned char *r = __builtin_return_address(0), *fp = __builtin_frame_address(1); vm_address_t a = 0; vm_size_t got = 0;
        /* movl local,%reg; movl %reg,4(%esp); movl $type,(%esp); call: only in that function */
        if (r[-12] == 0xc7 && r[-11] == 0x04 && r[-10] == 0x24 && *(const OSType *)(r - 9) == type && r[-22] == 0x8b && *(const int *)(r - 20) < 0
            && vm_read_overwrite(mach_task_self(), (vm_address_t)fp + 8, 4, (vm_address_t)&a, &got) == KERN_SUCCESS && a && own_icon(a, type, flags, image)) return 0; }
    return addicon_real(type, flags, image);
}
/* 10.4 has no way to let a running program come to the front without an icon in the Dock (later TruBlueEnvironment says that it is a UIElement).
   So the Dock is told that there is no such process when it asks about TruBlueEnvironment, before it makes an icon: it shows the Mac OS 9 applications, each with its own icon. */
static long (*procinfo_real)(const ProcessSerialNumber *, UInt32 *, char *, long, long *, char *, long);
static long h_procinfo(const ProcessSerialNumber *psn, UInt32 *info, char *path, long max, long *len, char *name, long nmax)
{
    long e = procinfo_real(psn, info, path, max, len, name, nmax);
    if (!(e & 0xffff) && info && info[8]) { int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_PID, info[8] }; struct kinfo_proc k; size_t l = sizeof k;
        if (!sysctl(mib, 4, &k, &l, 0, 0) && l && !strncmp(k.kp_proc.p_comm, "TruBlueEnvironm", 15)) { logf_("about TruBlueEnvironment: %lx\n", (unsigned long)info[5]); return procNotFound; } }
    return e;
}
static const struct rb_ { const char *name; void *repl; } icontab[] = { { "__ISAddSystemIconToImage", h_addicon } }, docktab[] = { { "_CPSGetProcessInfo", h_procinfo } };
#endif
struct rb { const char *name; void *repl; };
static const struct rb tab[] = { { "_LSOpenFSRef", h_LSOpenFSRef }, { "_LSOpenCFURLRef", h_LSOpenCFURLRef }, { "_LSOpenFromRefSpec", h_LSOpenFromRefSpec },
    { "_LSOpenFromURLSpec", h_LSOpenFromURLSpec }, { "_LSOpenItemsWithRole", h_LSOpenItemsWithRole }, { "_LSOpenURLsWithRole", h_LSOpenURLsWithRole },
    { "_LSOpenApplication", h_LSOpenApplication } };

static int rebind(const mh_t *mh, intptr_t slide, const struct rb *t, int nt)
{
    const struct load_command *lc = (const void *)(mh + 1); const struct symtab_command *st = 0; const struct dysymtab_command *dy = 0;
    const seg_t *link = 0, *segs[16]; int ns = 0, s, done = 0, r; uint32_t i, j, k;
    for (i = 0; i < mh->ncmds; i++, lc = (const void *)((const char *)lc + lc->cmdsize)) {
        if (lc->cmd == LC_SYMTAB) st = (const void *)lc; else if (lc->cmd == LC_DYSYMTAB) dy = (const void *)lc;
        else if (lc->cmd == SEG) { const seg_t *g = (const void *)lc; if (!strcmp(g->segname, "__LINKEDIT")) link = g; else if (ns < 16) segs[ns++] = g; }
    }
    if (!st || !dy || !link || !dy->nindirectsyms) return 0;
    {
        const char *base = (const char *)(link->vmaddr + slide - link->fileoff), *strs = base + st->stroff;
        const nl_t *syms = (const void *)(base + st->symoff); const uint32_t *ind = (const void *)(base + dy->indirectsymoff);
        for (s = 0; s < ns; s++) { const sec_t *sec = (const void *)(segs[s] + 1);
            for (j = 0; j < segs[s]->nsects; j++, sec++) {
                uint32_t ty = sec->flags & SECTION_TYPE, n; void **p = (void **)(sec->addr + slide);
#ifdef __i386__
                if (ty == S_SYMBOL_STUBS && sec->reserved2 == 5 && (sec->flags & S_ATTR_SELF_MODIFYING_CODE)) {     /* 32-bit programs for 10.5 and older: a table of jumps */
                    for (n = sec->size / 5, k = 0; k < n; k++) { uint32_t si = ind[sec->reserved1 + k]; const char *nm; unsigned char *q = (unsigned char *)(sec->addr + slide) + 5 * k;
                        if (si & (INDIRECT_SYMBOL_LOCAL | INDIRECT_SYMBOL_ABS)) continue;
                        nm = strs + syms[si].n_un.n_strx; if (nm[0] != '_') continue;
                        for (r = 0; r < nt; r++) if (!strcmp(nm, t[r].name)) { vm_protect(mach_task_self(), (vm_address_t)q, 5, 0, VM_PROT_ALL); *(int32_t *)(q + 1) = (char *)t[r].repl - (char *)(q + 5); q[0] = 0xe9; done++; } }
                    continue; }
#endif
                if (ty != S_LAZY_SYMBOL_POINTERS && ty != S_NON_LAZY_SYMBOL_POINTERS) continue;
                n = sec->size / sizeof(void *);
                for (k = 0; k < n; k++) { uint32_t si = ind[sec->reserved1 + k]; const char *nm;
                    if (si & (INDIRECT_SYMBOL_LOCAL | INDIRECT_SYMBOL_ABS)) continue;
                    nm = strs + syms[si].n_un.n_strx; if (nm[0] != '_') continue;
                    for (r = 0; r < nt; r++) if (!strcmp(nm, t[r].name)) {
                        if (p[k] != t[r].repl) { vm_protect(mach_task_self(), (vm_address_t)&p[k], sizeof(void *), 0, VM_PROT_READ | VM_PROT_WRITE | VM_PROT_COPY); p[k] = t[r].repl; } done++; }
                } } }
    }
    return done;
}
static int with_icons; static SInt32 os;
static void add_image(const struct mach_header *h, intptr_t slide)
{
    Dl_info di; int n;
    if (h->magic != MAGIC || !dladdr(h, &di) || !di.dli_fname) return;
#ifdef __LP64__
    if (strstr(di.dli_fname, "/LaunchServices.framework/")) {     /* only the badge: never the LSOpen* calls in there */
        if (!with_icons) return;
        if (!addicon_real) { addicon_real = dlsym(RTLD_DEFAULT, "_ISAddSystemIconToImage"); addfamily = dlsym(RTLD_DEFAULT, "_ISAddIconFamilyPtrToImage"); }
        if (addicon_real && access(support("badge.keep"), F_OK)) { n = rebind((const mh_t *)h, slide, (const struct rb *)icontab, 1); logf_("badge hook: %d\n", n); }
        return;
    }
#elif defined __i386__
    if (with_icons && strstr(di.dli_fname, os < 0x1050 ? "/HIServices.framework/" : "/LaunchServices.framework/")) {     /* where the badge is added */
        if (!addicon_real) { addicon_real = dlsym(RTLD_DEFAULT, "_ISAddSystemIconToImage"); if (os >= 0x1060) addfamily = dlsym(RTLD_DEFAULT, "_ISAddIconFamilyPtrToImage"); }
        if (addicon_real && access(support("badge.keep"), F_OK)) { n = rebind((const mh_t *)h, slide, (const struct rb *)icontab, 1); logf_("badge hook: %d\n", n); }
    }
    if (os < 0x1050 && strstr(di.dli_fname, "/MacOS/Dock")) {
        procinfo_real = dlsym(RTLD_DEFAULT, "CPSGetProcessInfo");
        if (procinfo_real) { n = rebind((const mh_t *)h, slide, (const struct rb *)docktab, 1); logf_("Dock hook: %d\n", n); }
    }
#endif
    if (strstr(di.dli_fname, "/LaunchServices.framework/") || strstr(di.dli_fname, "Classicus.osax")) return;
    n = rebind((const mh_t *)h, slide, tab, sizeof tab / sizeof *tab);
    if (n && strstr(di.dli_fname, "/MacOS/")) logf_("rebound %d in %s\n", n, di.dli_fname);
}
/* loaded by the scripting addition: loader.c */
__attribute__((constructor)) static void hook_init(void)
{
    static const char *never[] = { "Classicus", "ClassicDockProxy", "Classic Startup", "TruBlueEnvironment", "classicus-hook", 0 }, *icons[] = { "Finder", "Dock", "SystemUIServer", 0 };
    int i; SInt32 v = 0; const char *n = getprogname();
    for (i = 0; never[i]; i++) if (!strcmp(n, never[i])) return;
    for (i = 0; icons[i]; i++) if (!strcmp(n, icons[i])) with_icons = 1;
    Gestalt(gestaltSystemVersion, &v);
    if (v < 0x1040 || v >= 0x1070 || off()) return;
    os = v;
#ifdef __LP64__
    if (v < 0x1060) with_icons = 0;
#endif
    logf_("loaded\n");
    _dyld_register_func_for_add_image(add_image);
}
