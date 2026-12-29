/* Classicus UI shim: makes Tiger's Classic.prefPane and Classic.menu work on Mac OS X 10.5.
   It is loaded into patched copies of those bundles (LC_LOAD_DYLIB, see installer/classicus-setup) and
   rebinds only their imports, so System Preferences and SystemUIServer are otherwise untouched.
   On a PowerPC Mac with 10.4 the pane keeps Apple's own calls, and only libclassicus_pane is added to it. */
#include <Carbon/Carbon.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <dlfcn.h>
#include <signal.h>
#include <sys/sysctl.h>
#include <sys/wait.h>
#include <mach/mach.h>
#include <servers/bootstrap.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <mach-o/nlist.h>

static FILE *ui_log;
/* on an Intel Mac (under Rosetta) 10.4 has no Classic either: do as on 10.5 */
static int ui_rosetta(void) { int r = 1; size_t n = sizeof r; if (sysctlbyname("sysctl.proc_native", &r, &n, 0, 0)) r = 1; return !r; }
static int ui_is105(void) { static int v = -1; if (v < 0) { SInt32 g = 0; Gestalt(gestaltSystemVersion, &g); v = g >= 0x1050 || ui_rosetta(); } return v; }
static void ui_logf(const char *fmt, ...)
{
    va_list ap;
    if (!ui_log && getenv("CLASSICUS_ENGINE")) ui_log = stderr;      /* the Intel version: into Classicus.log */
    if (!ui_log) { ui_log = fopen("/tmp/classicus_ui.log", "a"); if (!ui_log) return; setvbuf(ui_log, 0, _IOLBF, 0); }
    va_start(ap, fmt); fprintf(ui_log, "[%d] ", getpid()); vfprintf(ui_log, fmt, ap); va_end(ap);
}
static void *ui_real(const char *name)
{
    static void *h; void *p;
    if (!h) h = dlopen("/System/Library/Frameworks/ApplicationServices.framework/ApplicationServices", RTLD_LAZY | RTLD_GLOBAL);
    p = h ? dlsym(h, name) : 0;
    if (!p) { void *c = dlopen("/System/Library/Frameworks/Carbon.framework/Carbon", RTLD_LAZY); p = c ? dlsym(c, name) : 0; }
    return p;
}
typedef long (*fn8)(long,long,long,long,long,long,long,long);
static pid_t ui_child;
static int cfg_log(void) { static int v = -1; if (v < 0) v = getenv("CLASSICUS_UI_LOG") || access("/tmp/classicus_ui.debug", F_OK) == 0; return v; }

struct ui_proc { UInt32 low, parent; OSType type, creator; UInt32 attrs; };
static int ui_fake_procs(struct ui_proc *out, int max);
static int ui_fake_index(const ProcessSerialNumber *p, struct ui_proc *fp, int nf);
static int ui_is_tbe_psn(const ProcessSerialNumber *p);
static pid_t ui_tbe_pid(void)
{
    int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_ALL, 0 }; size_t sz = 0, i, n; struct kinfo_proc *kp; pid_t r = 0;
    if (sysctl(mib, 3, 0, &sz, 0, 0) || !(kp = malloc(sz))) return 0;
    if (sysctl(mib, 3, kp, &sz, 0, 0) == 0) for (i = 0, n = sz / sizeof *kp; i < n; i++)
        if (!strncmp(kp[i].kp_proc.p_comm, "TruBlueEnviron", 14)) { r = kp[i].kp_proc.p_pid; break; }
    free(kp); return r;
}
static void ui_tell_classicus(const char *what)
{
    CFStringRef n = CFStringCreateWithCString(0, what, kCFStringEncodingUTF8);
    CFNotificationCenterPostNotification(CFNotificationCenterGetDistributedCenter(), n, 0, 0, true);
    CFRelease(n); ui_logf("posted %s\n", what);
}
static OSStatus ui_open_classicus(void)
{
    FSRef r; OSStatus e = FSPathMakeRef((const UInt8 *)"/Applications/Classicus.app", &r, 0);
    if (!e) { LSApplicationParameters ap = { 0, kLSLaunchDontSwitch, &r, 0, 0, 0, 0 }; e = LSOpenApplication(&ap, 0); }
    ui_logf("open Classicus.app = %ld\n", (long)e); return e;
}

static long u_CPSIsClassicRunningInAnySession(long a, long b, long c, long d, long e, long f, long g, long h)
{
    long r;
    if (ui_is105()) { r = procNotFound; if (a) *(Boolean *)a = false; }   /* as on 10.4: not running in another session */
    else { fn8 p = (fn8)ui_real("CPSIsClassicRunningInAnySession"); r = p ? p(a,b,c,d,e,f,g,h) : -1; }
    ui_logf("CPSIsClassicRunningInAnySession(%lx, %lx, %lx) = %ld -> %d\n", a, b, c, r, a ? *(Boolean *)a : -1);
    return r;
}
static long u_CPSStartClassicServices(long a, long b, long c, long d, long e, long f, long g, long h)
{
    long r;
    if (ui_is105()) { r = ui_open_classicus(); if (!r) ui_tell_classicus("com.classicus.start"); }
    else { fn8 p = (fn8)ui_real("CPSStartClassicServices"); r = p ? p(a,b,c,d,e,f,g,h) : -1; }
    ui_logf("CPSStartClassicServices(%lx, %lx, %lx, %lx) = %ld\n", a, b, c, d, r);
    return r;
}
/* exported for the patched bundles' dynamic lookup on 10.5, where the symbol is gone */
long CPSStartClassicServices(long a, long b, long c, long d, long e, long f, long g, long h) { return u_CPSStartClassicServices(a,b,c,d,e,f,g,h); }
static void ui_dump(const char *what, long p, int n)
{
    int i; if (!p) return; ui_logf("  %s:", what);
    for (i = 0; i < n; i++) fprintf(ui_log, " %08lx", ((unsigned long *)p)[i]);
    fprintf(ui_log, "\n");
}
#define WRAP(name, dumparg, dumpn) static long u_##name(long a, long b, long c, long d, long e, long f, long g, long h) \
    { static fn8 p; long r; if (!p) p = (fn8)ui_real(#name); r = p ? p(a,b,c,d,e,f,g,h) : -1; \
      ui_logf(#name "(%lx, %lx, %lx, %lx, %lx, %lx) = %ld\n", a, b, c, d, e, f, r); if (dumpn && r == 0) ui_dump(#name, dumparg, dumpn); return r; }
static long u_CPSPostKillRequest(long a, long b, long c, long d, long e, long f, long g, long h)
{
    static fn8 rp; long r; struct ui_proc fp[64]; int nf;
    if (!rp) rp = (fn8)ui_real("CPSPostKillRequest");
    if (ui_child > 0) {   /* Stop in Classic Startup's window */
        r = kill(ui_child, SIGTERM); usleep(500000); if (waitpid(ui_child, 0, WNOHANG) == 0) kill(ui_child, SIGKILL);
        ui_logf("CPSPostKillRequest: stopped TruBlueEnvironment %d = %ld\n", (int)ui_child, r); ui_child = 0; return r;
    }
    if (ui_is105() && (ui_is_tbe_psn((ProcessSerialNumber *)a) || ((nf = ui_fake_procs(fp, 64)) && ui_fake_index((ProcessSerialNumber *)a, fp, nf) == 0))) {
        ui_tell_classicus("com.classicus.forcequit"); r = 0;
    } else r = rp ? rp(a,b,c,d,e,f,g,h) : -1;
    ui_logf("CPSPostKillRequest(%lx, %lx, %lx) = %ld\n", a, b, c, r); ui_dump("psn", a, 2);
    return r;
}
/* ---- 10.5: Classic's processes, as the pane and the menu extra expect to find them ----
   Real CPS processes are listed first; then Classic Support ('FNDR'/'bbox', the Finder stand-in) and each Mac OS 9
   application, with the fake PSNs the TBE shim gave them (from /tmp/classicus-<uid>.ready and .apps).
   TruBlueEnvironment's own entry is reported as 'APPL'/'bbox' like on 10.4. Info layout (from 10.4):
   [0..1] parent PSN, [2] pid, [3] ?, [4] ?, [5] attributes, [6] type, [7] creator, [8] ?. */
static int ui_fake_procs(struct ui_proc *out, int max)
{
    char p[64], line[1024]; FILE *f; int n = 0; unsigned long fndr = 0, pid = 0;
    snprintf(p, sizeof p, "/tmp/classicus-%d.ready", (int)getuid());
    if (!(f = fopen(p, "r"))) return 0;
    if (fscanf(f, "%lu %lx", &pid, &fndr) < 2) fndr = 0;
    fclose(f);
    if (!fndr || !ui_tbe_pid()) return 0;
    out[n].low = (UInt32)fndr; out[n].parent = 1; out[n].type = 'FNDR'; out[n].creator = 'bbox'; out[n].attrs = 0x400; n++;
    snprintf(p, sizeof p, "/tmp/classicus-%d.apps", (int)getuid());
    if ((f = fopen(p, "r"))) {
        while (n < max && fgets(line, sizeof line, f)) {
            unsigned long low; char cr[8] = "";
            if (sscanf(line, "%lx\t%4c", &low, cr) == 2) {
                out[n].low = (UInt32)low; out[n].parent = (UInt32)fndr; out[n].type = 'APPL';
                memcpy(&out[n].creator, cr, 4); out[n].attrs = 0; n++;
            }
        }
        fclose(f);
    }
    return n;
}
static int ui_fake_index(const ProcessSerialNumber *p, struct ui_proc *fp, int nf)
{
    int i; if (!p || p->highLongOfPSN) return -1;
    for (i = 0; i < nf; i++) if (fp[i].low == p->lowLongOfPSN) return i;
    return -1;
}
static int ui_is_tbe_psn(const ProcessSerialNumber *p)
{
    pid_t pid = 0, t = ui_tbe_pid();
    return t && p && GetProcessPID(p, &pid) == 0 && pid == t;
}
static long u_CPSGetNextProcess(long a, long b, long c, long d, long e, long f, long g, long h)
{
    static fn8 rp; long r; ProcessSerialNumber *p = (ProcessSerialNumber *)a;
    struct ui_proc fp[64]; int nf, i;
    if (!rp) rp = (fn8)ui_real("CPSGetNextProcess");
    if (!ui_is105() || !p) { r = rp(a,b,c,d,e,f,g,h); goto out; }
    nf = ui_fake_procs(fp, 64);
    i = ui_fake_index(p, fp, nf);
    if (i >= 0) {                                       /* inside our list: the next fake one, or the end */
        if (i + 1 < nf) { p->highLongOfPSN = 0; p->lowLongOfPSN = fp[i + 1].low; r = 0; } else r = procNotFound;
        goto out;
    }
    r = rp(a,b,c,d,e,f,g,h);
    if (r != 0 && nf) { p->highLongOfPSN = 0; p->lowLongOfPSN = fp[0].low; r = 0; }   /* after the real ones */
out:
    if (cfg_log()) ui_logf("CPSGetNextProcess = %ld -> %lx.%lx\n", r, p ? (long)p->highLongOfPSN : -1, p ? (long)p->lowLongOfPSN : -1);
    return r;
}
static long u_CPSGetProcessInfo(long a, long b, long c, long d, long e, long f, long g, long h)
{
    static fn8 rp; long r; const ProcessSerialNumber *p = (const ProcessSerialNumber *)a; UInt32 *info = (UInt32 *)b;
    struct ui_proc fp[64]; int nf, i;
    if (!rp) rp = (fn8)ui_real("CPSGetProcessInfo");
    if (ui_is105() && (nf = ui_fake_procs(fp, 64)) && (i = ui_fake_index(p, fp, nf)) >= 0) {
        /* fill everything (info and the other outputs, e.g. name objects) from TBE's real entry, then patch */
        ProcessSerialNumber tp; pid_t tpid = ui_tbe_pid();
        if (tpid && GetProcessForPID(tpid, &tp) == 0) rp((long)&tp, b, c, d, e, f, g, h);
        if (info) { info[1] = fp[i].parent; info[2] = (UInt32)ui_tbe_pid(); info[4] = fp[i].type == 'FNDR' ? 0 : 0;
                    info[5] = fp[i].attrs; info[6] = fp[i].type; info[7] = fp[i].creator; info[8] = 0xffffffff; }
        r = 0;
    } else {
        r = rp(a,b,c,d,e,f,g,h);
        if (r == 0 && info && ui_is105() && ui_is_tbe_psn(p)) { info[2] = (UInt32)ui_tbe_pid(); info[6] = 'APPL'; info[7] = 'bbox'; info[8] = 0xffffffff;
            if (ui_child > 0) info[4] = 0; }     /* a Classic process (on 10.4, Mac OS 9's input registers one early): Classic Startup only passes clicks and keys on when it sees one */
    }
    if (cfg_log()) { ui_logf("CPSGetProcessInfo(%lx.%lx, e %lx) = %ld\n", p ? (long)p->highLongOfPSN : -1, p ? (long)p->lowLongOfPSN : -1, e, r);
                     if (r == 0) { ui_dump("info", b, 10); if (e) ui_dump("e", e, 8); } }
    return r;
}
/* Classic Startup (the real 10.4 one, patched) starts TruBlueEnvironment with CPSLaunchApplication(path, len, 0x200,
   0x400, 0, &psn). 10.5's version crashes, so start it directly and, like 10.4's, return once it has checked in:
   Classic Startup looks up TBE's "BlueBoxMarker" port straight afterwards. */
static pid_t ui_child;
static long u_CPSLaunchApplication(long a, long b, long c, long d, long e, long f, long g, long h)
{
    static fn8 rp; long r; int i, st; mach_port_t mk = 0; const char *path = (const char *)a;
    if (!ui_is105() || !path) { if (!rp) rp = (fn8)ui_real("CPSLaunchApplication"); r = rp ? rp(a,b,c,d,e,f,g,h) : -1; }
    else {
        ui_child = fork();
        if (ui_child == 0) { const char *eng = getenv("CLASSICUS_ENGINE");    /* Intel: the translator, which starts TruBlueEnvironment */
            setpgid(0, 0); for (i = 3; i < 64; i++) close(i); if (eng) execl(eng, eng, path, (char *)0); else execl(path, path, (char *)0); _exit(127); }
        r = ui_child > 0 ? -1712 : -1;
        for (i = 0; r == -1712 && i < 600; i++) {   /* up to 30 s */
            if (bootstrap_look_up(bootstrap_port, "BlueBoxMarker", &mk) == 0) r = 0;
            else if (waitpid(ui_child, &st, WNOHANG) == ui_child) { ui_child = 0; r = -1; }
            else usleep(50000);
        }
        if (r == 0 && f) GetProcessForPID(getenv("CLASSICUS_ENGINE") ? ui_tbe_pid() : ui_child, (ProcessSerialNumber *)f);
    }
    ui_logf("CPSLaunchApplication(%s, %lx, %lx, %lx, %lx, %lx) = %ld, pid %d\n", path ? path : "", b, c, d, e, f, r, (int)ui_child);
    return r;
}
WRAP(CGSCopySessionList, 0, 0)
static void ui_ae_info(const AppleEvent *ev, char *out, size_t n)
{
    OSType cls = 0, eid = 0; DescType t; Size sz; AEAddressDesc tgt; char addr[64] = "";
    AEGetAttributePtr(ev, keyEventClassAttr, typeType, &t, &cls, sizeof cls, &sz);
    AEGetAttributePtr(ev, keyEventIDAttr, typeType, &t, &eid, sizeof eid, &sz);
    if (AEGetAttributeDesc(ev, keyAddressAttr, typeWildCard, &tgt) == 0) {
        long d[4] = {0}; Size s = AEGetDescDataSize(&tgt); AEGetDescData(&tgt, d, sizeof d);
        snprintf(addr, sizeof addr, "'%.4s' %ld: %lx %lx", (char *)&tgt.descriptorType, (long)s, d[0], d[1]);
        AEDisposeDesc(&tgt);
    }
    snprintf(out, n, "'%.4s'/'%.4s' to %s", (char *)&cls, (char *)&eid, addr);
}
/* Ask TBE (through its FIFO) to send this event to Mac OS 9's Classic Support and hand back the reply. */
static OSStatus ui_ae_relay(const AppleEvent *ev, AppleEvent *reply)
{
    char req[128], rep[128], cmd[300]; Size fl = AESizeOfFlattenedDesc(ev); char *buf; FILE *f; int fd, i; OSStatus err = connectionInvalid;
    static int seq;
    snprintf(req, sizeof req, "/tmp/classicus-%d.aereq%d.%d", (int)getuid(), (int)getpid(), seq);
    snprintf(rep, sizeof rep, "/tmp/classicus-%d.aerep%d.%d", (int)getuid(), (int)getpid(), seq++);
    unlink(rep);
    if (!(buf = malloc(fl)) || AEFlattenDesc(ev, buf, fl, &fl) || !(f = fopen(req, "wb"))) { free(buf); return err; }
    fwrite(buf, 1, fl, f); fclose(f); free(buf);
    snprintf(cmd, sizeof cmd, "!aerelay %s\t%s\n", req, rep);
    { char fifo[128]; snprintf(fifo, sizeof fifo, "/tmp/classicus-%d.fifo", (int)getuid());
      if ((fd = open(fifo, O_WRONLY | O_NONBLOCK)) >= 0) { write(fd, cmd, strlen(cmd)); close(fd); } else { unlink(req); return err; } }
    for (i = 0; i < 70 && access(rep, F_OK); i++) usleep(100000);   /* up to 7 s */
    if ((f = fopen(rep, "rb"))) {
        long len; fseek(f, 0, SEEK_END); len = ftell(f); rewind(f);
        if (len > 0 && (buf = malloc(len)) && fread(buf, 1, len, f) == (size_t)len) { AEDesc d; if (!AEUnflattenDesc(buf, &d)) { if (reply) *reply = d; else AEDisposeDesc(&d); err = noErr; } }
        if (len > 0) free(buf);
        fclose(f);
    }
    unlink(req); unlink(rep);
    return err;
}
static long u_AESendMessage(long a, long b, long c, long d, long e, long f, long g, long h)
{
    static fn8 p; long r; char info[160]; if (!p) p = (fn8)ui_real("AESendMessage");
    ui_ae_info((const AppleEvent *)a, info, sizeof info);
    if (ui_is105()) {
        const AppleEvent *ev = (const AppleEvent *)a; OSType cls = 0, eid = 0; DescType t; Size sz; ProcessSerialNumber tp = {0, 0};
        struct ui_proc fp[64]; int nf = ui_fake_procs(fp, 64);
        AEGetAttributePtr(ev, keyEventClassAttr, typeType, &t, &cls, sizeof cls, &sz);
        AEGetAttributePtr(ev, keyEventIDAttr, typeType, &t, &eid, sizeof eid, &sz);
        if (AEGetAttributePtr(ev, keyAddressAttr, typeProcessSerialNumber, &t, &tp, sizeof tp, &sz) == 0 && nf && tp.highLongOfPSN == 0 && tp.lowLongOfPSN == fp[0].low) {
            long rr = 0;
            if (eid == 'shut' || eid == 'quit') ui_tell_classicus("com.classicus.stop");
            else if (eid == 'rest') ui_tell_classicus("com.classicus.restart");
            else rr = ui_ae_relay(ev, (AppleEvent *)b);   /* e.g. 'bevt'/'rpri', 'rver' (Memory/Versions tab) */
            ui_logf("AESendMessage(%s) handled by Classicus = %ld\n", info, rr);
            if (b && rr) AEInitializeDescInline((AEDesc *)b);
            return rr;
        }
    }
    r = p ? p(a,b,c,d,e,f,g,h) : -1;
    ui_logf("AESendMessage(%s, mode %lx, timeout %ld) = %ld\n", info, c, d, r);
    return r;
}
/* the Process Manager view of the same processes (the pane's Stop looks for Classic Support with these) */
static long u_GetNextProcess(long a, long b, long c, long d, long e, long f, long g, long h)
{
    ProcessSerialNumber *p = (ProcessSerialNumber *)a; struct ui_proc fp[64]; int nf, i; long r;
    if (!ui_is105() || !p) return GetNextProcess(p);
    nf = ui_fake_procs(fp, 64);
    if ((i = ui_fake_index(p, fp, nf)) >= 0) {
        if (i + 1 < nf) { p->highLongOfPSN = 0; p->lowLongOfPSN = fp[i + 1].low; return 0; }
        p->highLongOfPSN = 0; p->lowLongOfPSN = 0; return procNotFound;
    }
    r = GetNextProcess(p);
    if (r != 0 && nf) { p->highLongOfPSN = 0; p->lowLongOfPSN = fp[0].low; r = 0; }
    return r;
}
static long u_GetProcessInformation(long a, long b, long c, long d, long e, long f, long g, long h)
{
    const ProcessSerialNumber *p = (const ProcessSerialNumber *)a; ProcessInfoRec *ir = (ProcessInfoRec *)b;
    struct ui_proc fp[64]; int nf, i; OSErr r;
    if (ui_is105() && ir && (nf = ui_fake_procs(fp, 64)) && (i = ui_fake_index(p, fp, nf)) >= 0) {
        ProcessSerialNumber tp; pid_t tpid = ui_tbe_pid(); StringPtr name = ir->processName; char line[1024], path[64]; FILE *fh; const char *nm = "Classic Support";
        if (!tpid || GetProcessForPID(tpid, &tp)) return procNotFound;
        r = GetProcessInformation(&tp, ir);
        ir->processNumber = *p; ir->processType = fp[i].type; ir->processSignature = fp[i].creator;
        if (i > 0) {   /* an application: its name from the .apps file */
            snprintf(path, sizeof path, "/tmp/classicus-%d.apps", (int)getuid());
            if ((fh = fopen(path, "r"))) { while (fgets(line, sizeof line, fh)) { unsigned long low; char *t;
                if (sscanf(line, "%lx", &low) == 1 && low == p->lowLongOfPSN && (t = strchr(line, '\t')) && (t = strchr(t + 1, '\t'))) {
                    static char n2[256]; char *e2; strlcpy(n2, t + 1, sizeof n2); if ((e2 = strchr(n2, '\t'))) *e2 = 0; if ((e2 = strchr(n2, '\n'))) *e2 = 0; nm = n2; } }
              fclose(fh); }
        }
        if (name) { size_t l = strlen(nm); if (l > 63) l = 63; name[0] = (unsigned char)l; memcpy(name + 1, nm, l); }
        if (cfg_log()) ui_logf("GetProcessInformation(fake %lx) = %d '%.4s'/'%.4s' %s\n", (long)p->lowLongOfPSN, r, (char *)&ir->processType, (char *)&ir->processSignature, nm);
        return r;
    }
    return GetProcessInformation(p, ir);
}
static long u_GetFrontProcess(long a, long b, long c, long d, long e, long f, long g, long h)
{ long r = GetFrontProcess((ProcessSerialNumber *)a); if (cfg_log()) { ui_logf("GetFrontProcess = %ld\n", r); ui_dump("psn", a, 2); } return r; }
static long u_bootstrap_look_up(long a, long b, long c, long d, long e, long f, long g, long h)
{ long r = bootstrap_look_up((mach_port_t)a, (char *)b, (mach_port_t *)c); ui_logf("bootstrap_look_up(\"%s\") = %ld\n", b ? (char *)b : "", r); return r; }
static long u_kill(long a, long b, long c, long d, long e, long f, long g, long h)
{ long r = kill((pid_t)a, (int)b); ui_logf("kill(%ld, %ld) = %ld\n", a, b, r); return r; }
static long u_popen(long a, long b, long c, long d, long e, long f, long g, long h)
{ long r = (long)popen((char *)a, (char *)b); ui_logf("popen(\"%s\")\n", a ? (char *)a : ""); return r; }

/* "Start Classic when you log in" and "Hide Classic while starting": the pane edits the per-host loginwindow preferences,
   where 10.4 keeps its login items. 10.5's loginwindow only reads the ordinary (any host) ones, so use those. */
static CFStringRef ui_host(CFStringRef app, CFStringRef host)
{ return ui_is105() && app && CFEqual(app, CFSTR("loginwindow")) ? kCFPreferencesAnyHost : host; }
static long u_CFPreferencesCopyValue(long a, long b, long c, long d, long e, long f, long g, long h)
{ return (long)CFPreferencesCopyValue((CFStringRef)a, (CFStringRef)b, (CFStringRef)c, ui_host((CFStringRef)b, (CFStringRef)d)); }
/* On an Intel Mac with 10.4 these two would end programs of Mac OS X, see Folders.m */
static int ui_no_key(CFStringRef k, CFStringRef app) { return ui_rosetta() && k && app && CFEqual(app, CFSTR("com.apple.Classic")) && (CFEqual(k, CFSTR("BlessedDirID")) || CFEqual(k, CFSTR("SystemVRefNum"))); }
static long u_CFPreferencesSetValue(long a, long b, long c, long d, long e, long f, long g, long h)
{ if (ui_no_key((CFStringRef)a, (CFStringRef)c)) return 0; CFPreferencesSetValue((CFStringRef)a, (CFPropertyListRef)b, (CFStringRef)c, (CFStringRef)d, ui_host((CFStringRef)c, (CFStringRef)e)); return 0; }
static long u_CFPreferencesSynchronize(long a, long b, long c, long d, long e, long f, long g, long h)
{ return CFPreferencesSynchronize((CFStringRef)a, (CFStringRef)b, ui_host((CFStringRef)a, (CFStringRef)c)); }

/* Clicks and keys in the startup window go to a process that Mac OS 9 registers with 10.4's Core Graphics, which is not there on
   later systems: give them to the TBE shim, through its FIFO. */
static long ui_pass_event(const unsigned char *rec)
{
    char line[8 + 2 * 0xac + 2] = "!event ", fifo[64]; int i, n = 7, fd; long r = -1;
    for (i = 0; i < 0xac; i++) n += sprintf(line + n, "%02x", rec[i]);
    line[n++] = '\n';
    snprintf(fifo, sizeof fifo, "/tmp/classicus-%d.fifo", (int)getuid());
    if ((fd = open(fifo, O_WRONLY | O_NONBLOCK)) >= 0) { r = write(fd, line, n) == n ? 0 : -1; close(fd); }
    if (cfg_log()) ui_logf("event type %lx at %d,%d passed on: %ld\n", *(UInt32 *)(rec + 8), (int)*(float *)(rec + 0xc), (int)*(float *)(rec + 0x10), r);
    return r ? -600 : 0;
}
static long u_CPSPostEventTo(long a, long b, long c, long d, long e, long f, long g, long h)
{
    static fn8 p; unsigned char rec[0xac]; const unsigned char *v = (const unsigned char *)b;     /* type, x, y, ?, flags, ?, data */
    if (!ui_is105() || !v) { if (!p) p = (fn8)ui_real("CPSPostEventTo"); return p ? p(a,b,c,d,e,f,g,h) : -1; }
    memset(rec, 0, sizeof rec);
    memcpy(rec + 8, v, 4); memcpy(rec + 0xc, v + 4, 8); memcpy(rec + 0x14, v + 4, 8); memcpy(rec + 0x24, v + 0x10, 4); memcpy(rec + 0x6c, v + 0x18, 0x10);
    return ui_pass_event(rec);
}
static long u_CPSPostEventRecordTo(long a, long b, long c, long d, long e, long f, long g, long h)
{
    static fn8 p;
    if (!ui_is105() || !b) { if (!p) p = (fn8)ui_real("CPSPostEventRecordTo"); return p ? p(a,b,c,d,e,f,g,h) : -1; }
    return ui_pass_event((const unsigned char *)b);
}
struct ui_rebind { const char *name; void *repl; };
/* Classic Startup quits when Classic is up. Rosetta sometimes crashed while it cleaned up after the program ("Classic Startup quit
   unexpectedly", on a Core Duo with 10.6), so on Intel Macs the program ends at once. */
static void u_exit(int st) { if (getenv("CLASSICUS_ENGINE")) { ui_logf("exit(%d)\n", st); _exit(st); } exit(st); }
static struct ui_rebind ui_rb[] = {
    { "_exit", (void *)u_exit },
    { "_CPSIsClassicRunningInAnySession", u_CPSIsClassicRunningInAnySession },
    { "_CPSStartClassicServices", u_CPSStartClassicServices },
    { "_CPSPostKillRequest", u_CPSPostKillRequest },
    { "_CPSGetNextProcess", u_CPSGetNextProcess },
    { "_CPSGetProcessInfo", u_CPSGetProcessInfo },
    { "_CPSLaunchApplication", u_CPSLaunchApplication },
    { "_CPSPostEventTo", u_CPSPostEventTo },
    { "_CPSPostEventRecordTo", u_CPSPostEventRecordTo },
    { "_CGSCopySessionList", u_CGSCopySessionList },
    { "_AESendMessage", u_AESendMessage },
    { "_GetNextProcess", u_GetNextProcess },
    { "_GetProcessInformation", u_GetProcessInformation },
    { "_GetFrontProcess", u_GetFrontProcess },
    { "_bootstrap_look_up", u_bootstrap_look_up },
    { "_kill", u_kill },
    { "_popen", u_popen },
    { "_CFPreferencesCopyValue", u_CFPreferencesCopyValue },
    { "_CFPreferencesSetValue", u_CFPreferencesSetValue },
    { "_CFPreferencesSynchronize", u_CFPreferencesSynchronize },
};

static void ui_rebind_image(const struct mach_header *mh, intptr_t slide)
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
    if (!st || !dy || !linkedit) return;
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
                    for (r = 0; r < sizeof ui_rb / sizeof *ui_rb; r++) if (!strcmp(nm, ui_rb[r].name)) { ptrs[k] = ui_rb[r].repl; done++; }
                }
            }
        }
    }
    ui_logf("rebound %u imports\n", done);
}
/* the pane's extra checkbox lives in a library of its own, because it needs Cocoa and this one is also loaded elsewhere */
static void ui_pane_timer(CFRunLoopTimerRef t, void *info)
{
    void *h = dlopen("/Library/Classicus/libclassicus_pane.dylib", RTLD_NOW); void (*start)(void) = h ? dlsym(h, "classicus_pane_start") : 0;
    if (start) start(); else ui_logf("no pane library: %s\n", dlerror());
}
static void ui_add_image(const struct mach_header *mh, intptr_t slide)
{
    Dl_info di;
    if (!dladdr(mh, &di) || !di.dli_fname) return;
    if (strstr(di.dli_fname, "Classic.prefPane/") || strstr(di.dli_fname, "Classic.menu/") || strstr(di.dli_fname, "Classic Startup.app/Contents/MacOS/")) {
        if (ui_is105()) { ui_logf("image %s\n", di.dli_fname); ui_rebind_image(mh, slide); }     /* on a PowerPC Mac with 10.4 only the pane gets something more */
        if (strstr(di.dli_fname, "Classic.prefPane/")) {
            CFRunLoopTimerRef t = CFRunLoopTimerCreate(0, CFAbsoluteTimeGetCurrent() + 0.05, 0, 0, 0, ui_pane_timer, 0);
            CFRunLoopAddTimer(CFRunLoopGetMain(), t, kCFRunLoopCommonModes); CFRelease(t);
        }
    }
}
__attribute__((constructor)) static void ui_init(void)
{
    if (getenv("CLASSICUS_ENGINE")) unsetenv("DYLD_INSERT_LIBRARIES");      /* only for this program, not for those it starts */
    _dyld_register_func_for_add_image(ui_add_image);
}
