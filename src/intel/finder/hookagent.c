/* classicus-hook: a small per-user agent (a LaunchAgent) that makes the Finder, the Dock, SystemUIServer and the user's applications load the
   Classicus hook (hook.c), now and each time one of them starts again. A program that crashes soon after loading it, twice, is left alone from
   then on: its name goes into the file hook.skip, one name on each line, which may also be edited by hand.
   classicus-hook once = do it once and say what happened; classicus-hook <process number> = only that one. */
#include <Carbon/Carbon.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <time.h>
#include <sys/sysctl.h>
#include <sys/stat.h>
#include <dirent.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#define NWHO 128
/* core: the three that are there all the time, found by their names; the others are the applications in the Dock */
static struct who { char name[64]; pid_t pid; time_t at, next; int core, done, tries; } who[NWHO] = { { "Finder", 0, 0, 0, 1 }, { "Dock", 0, 0, 0, 1 }, { "SystemUIServer", 0, 0, 0, 1 } };
static struct early { char name[64]; int n; } early[64];
static char support[1024];
static int listed(const char *name)
{
    char p[1100], l[256]; FILE *f; int r = 0;
    snprintf(p, sizeof p, "%s/hook.skip", support); if (!(f = fopen(p, "r"))) return 0;
    while (!r && fgets(l, sizeof l, f)) { l[strcspn(l, "\r\n")] = 0; r = !strcmp(l, name); }
    fclose(f); return r;
}
/* It ended soon after the hook was loaded. Did it crash? Then there is a report about it, a little later. */
static struct end { char name[64]; time_t at, due; } ends[16];
static void gone(struct who *w)
{
    int i;
    if (!w->done || time(0) - w->at >= 20) return;
    for (i = 0; i < 16; i++) if (!ends[i].due) { strlcpy(ends[i].name, w->name, sizeof ends[i].name); ends[i].at = w->at; ends[i].due = time(0) + 20; return; }
}
static void check_ends(void)
{
    int i, k; char p[1100], dir[1024]; const char *h = getenv("HOME");
    snprintf(dir, sizeof dir, "%s/Library/Logs/DiagnosticReports", h ? h : "");
    for (k = 0; k < 16; k++) if (ends[k].due && time(0) >= ends[k].due) { struct end e = ends[k]; DIR *d = opendir(dir); struct dirent *f; int crash = 0; FILE *o;
        ends[k].due = 0; if (!d) continue;
        while (!crash && (f = readdir(d))) { struct stat st; if (strncmp(f->d_name, e.name, strlen(e.name)) || !strstr(f->d_name, ".crash")) continue;
            snprintf(p, sizeof p, "%s/%s", dir, f->d_name); if (!stat(p, &st) && st.st_mtime >= e.at) crash = 1; }
        closedir(d); if (!crash) continue;
        for (i = 0; i < 64 && early[i].name[0] && strcmp(early[i].name, e.name); i++) ;
        if (i == 64) continue;
        strlcpy(early[i].name, e.name, sizeof early[i].name); if (++early[i].n < 2) continue;
        snprintf(p, sizeof p, "%s/hook.skip", support); if ((o = fopen(p, "a"))) { fprintf(o, "%s\n", e.name); fclose(o); }
        printf("%s crashed twice: left alone\n", e.name); fflush(stdout); }
}
static OSStatus event(pid_t p, AEEventClass c, AEEventID i, long wait)
{
    AEAddressDesc a; AppleEvent ev, r = { typeNull, 0 }; OSStatus e;
    if ((e = AECreateDesc(typeKernelProcessID, &p, sizeof p, &a))) return e;
    e = AECreateAppleEvent(c, i, &a, kAutoGenerateReturnID, kAnyTransactionID, &ev); AEDisposeDesc(&a); if (e) return e;
    e = AESendMessage(&ev, &r, kAEWaitReply | kAENeverInteract, wait);
    if (!e && r.descriptorType != typeNull) { SInt32 n = 0; if (!AEGetParamPtr(&r, keyErrorNumber, typeSInt32, 0, &n, 4, 0)) e = n; }
    AEDisposeDesc(&ev); AEDisposeDesc(&r); return e;
}
static OSStatus load(pid_t p, long wait)
{
    event(p, kASAppleScriptSuite, kGetAEUT, wait);       /* makes the program look for scripting additions */
    return event(p, 'Clsc', 'load', wait);
}
/* What the Finder drew before it had the hook still has the "can't be opened" badge on Mac OS 9 applications: at login, the desktop and the
   windows that open again. Have it draw the applications there once more. */
static void redraw(void)
{
    /* twice: at login the Finder may still be opening its windows */
    system("for t in 1 10; do sleep $t; /usr/bin/osascript -e 'tell application \"Finder\"' -e 'try' -e 'update (every application file of desktop)' -e 'end try' "
           "-e 'repeat with i from 1 to (count Finder windows)' -e 'try' -e 'set t to (target of Finder window i) as alias' -e 'update (every application file of folder t)' "
           "-e 'end try' -e 'end repeat' -e 'end tell'; done > /dev/null 2>&1 &");
}
/* 10.5 cuts the names after 15 characters */
static int ours(const char *n) { return !strcmp(n, "Classicus") || !strncmp(n, "ClassicDockProxy", 15) || !strcmp(n, "Classic Startup") || !strncmp(n, "TruBlueEnvironm", 15); }
static void look(void)
{
    int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_UID, getuid() }, i, n; unsigned k; size_t l = 0; struct kinfo_proc *kp; ProcessSerialNumber psn = { 0, kNoProcess };
    if (sysctl(mib, 4, 0, &l, 0, 0) || !(kp = malloc(l += 8192))) return;
    if (sysctl(mib, 4, kp, &l, 0, 0)) { free(kp); return; }
    n = l / sizeof *kp;
    for (k = 0; k < NWHO; k++) { struct who *w = &who[k]; pid_t p = 0;
        if (!w->name[0]) continue;
        for (i = 0; i < n; i++) if (kp[i].kp_proc.p_stat != SZOMB && (w->core ? !strcmp(kp[i].kp_proc.p_comm, w->name) : kp[i].kp_proc.p_pid == w->pid)) p = kp[i].kp_proc.p_pid;
        if (p == w->pid) continue;
        if (w->pid) gone(w);
        if (!w->core) { memset(w, 0, sizeof *w); continue; }
        w->pid = p; w->done = 0; w->tries = 0; w->at = time(0); w->next = w->at + 2;
    }
    while (GetNextProcess(&psn) == noErr) {
        ProcessInfoRec r; pid_t p = 0; struct who *w = 0; const char *nm = 0; Str255 dummy;
        memset(&r, 0, sizeof r); r.processInfoLength = sizeof r; r.processName = dummy;
        if (GetProcessInformation(&psn, &r) || (r.processMode & modeOnlyBackground) || GetProcessPID(&psn, &p) || p <= 0) continue;
        for (i = 0; i < n && kp[i].kp_proc.p_pid != p; i++) ;
        if (i == n || ours(nm = kp[i].kp_proc.p_comm)) continue;
        for (k = 0; k < NWHO; k++) { if (who[k].name[0] && who[k].pid == p) break; if (!w && !who[k].name[0]) w = &who[k]; }
        if (k < NWHO || !w) continue;
        strlcpy(w->name, nm, sizeof w->name); w->pid = p; w->at = time(0); w->next = w->at + 4;
        if (listed(nm)) w->tries = 99;
    }
    free(kp);
}
/* once per login: open Classicus if Classic is to start then, or its menu is to be in the menu bar (settings of the Classic pane) */
static void at_login(const char *home)
{
    char p[1024], was[64] = "", now[64] = ""; int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_ALL, 0 }, i, n; size_t l = 0; struct kinfo_proc *kp; FILE *f; FSRef r; Boolean ok; CFStringRef d = CFSTR("net.classicus.Classicus");
    if (sysctl(mib, 3, 0, &l, 0, 0) || !(kp = malloc(l += 8192))) return;
    if (!sysctl(mib, 3, kp, &l, 0, 0)) for (n = l / sizeof *kp, i = 0; i < n; i++) if (!strcmp(kp[i].kp_proc.p_comm, "loginwindow") && (!now[0] || kp[i].kp_eproc.e_ucred.cr_uid == getuid()))
        snprintf(now, sizeof now, "%d %ld", kp[i].kp_proc.p_pid, (long)kp[i].kp_proc.p_starttime.tv_sec);
    free(kp);
    snprintf(p, sizeof p, "%s/Library/Application Support/Classicus/login", home);
    if ((f = fopen(p, "r"))) { fgets(was, sizeof was, f); fclose(f); }
    if (!strcmp(was, now)) return;
    if ((f = fopen(p, "w"))) { fputs(now, f); fclose(f); }
    if (!was[0]) return;                 /* just installed: this is not a login */
    if (!CFPreferencesGetAppBooleanValue(CFSTR("StartClassicAtLogin"), d, &ok) && !CFPreferencesGetAppBooleanValue(CFSTR("ShowClassicMenu"), d, &ok)) return;
    snprintf(p, sizeof p, "%s/Library/Application Support/Classicus/app-path", home);
    if ((f = fopen(p, "r"))) { if (!fgets(p, sizeof p, f)) p[0] = 0; fclose(f); p[strcspn(p, "\n")] = 0;
        if (!FSPathMakeRef((UInt8 *)p, &r, 0)) { CFStringRef a = CFSTR("-atlogin"); CFArrayRef av = CFArrayCreate(0, (const void **)&a, 1, &kCFTypeArrayCallBacks); LSApplicationParameters ap = { 0, kLSLaunchDontSwitch, &r, 0, 0, av, 0 };
            sleep(4);
            {   /* 10.4 doesn't pass arguments on: Classicus looks for this file */
                char f[64]; int o; snprintf(f, sizeof f, "/tmp/classicus-%d.atlogin", (int)getuid()); unlink(f); if ((o = open(f, O_WRONLY | O_CREAT | O_EXCL, 0600)) >= 0) close(o); }
            printf("Classicus at login: %ld\n", (long)LSOpenApplication(&ap, 0)); fflush(stdout); CFRelease(av); } }
}
/* The printer "Classicus Paper" sends its jobs to a port of this Mac. From 10.5 on launchd listens there and starts classicus-paper; 10.4 has no
   agents of a user's own, so this does it. */
static void paper(void)
{
    static int s = -1, no; char p[1100]; int c;
    if (no) return;
    if (s < 0) {
        SInt32 v = 0; struct sockaddr_in a; int on = 1;
        if (Gestalt(gestaltSystemVersion, &v) || v >= 0x1050) { no = 1; return; }
        snprintf(p, sizeof p, "%s/classicus-paper", support); if (access(p, X_OK)) return;
        memset(&a, 0, sizeof a); a.sin_len = sizeof a; a.sin_family = AF_INET; a.sin_port = htons(29105); a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if ((s = socket(AF_INET, SOCK_STREAM, 0)) < 0) return;
        setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on); fcntl(s, F_SETFL, O_NONBLOCK); fcntl(s, F_SETFD, FD_CLOEXEC); signal(SIGCHLD, SIG_IGN);
        if (bind(s, (struct sockaddr *)&a, sizeof a) || listen(s, 5)) { close(s); s = -1; return; }
    }
    while ((c = accept(s, 0, 0)) >= 0) {
        snprintf(p, sizeof p, "%s/classicus-paper", support); fcntl(c, F_SETFL, 0);
        if (!fork()) { signal(SIGCHLD, SIG_DFL); dup2(c, 0); if (c > 2) close(c); execl(p, p, (char *)0); _exit(1); }
        close(c);
    }
}
int main(int argc, char **argv)
{
    pid_t drawn = 0;
    int once = argc > 1 && !strcmp(argv[1], "once"); unsigned k; char off[1100]; const char *h = getenv("HOME");
    snprintf(support, sizeof support, "%s/Library/Application Support/Classicus", h ? h : ""); snprintf(off, sizeof off, "%s/hook.off", support);
    if (argc > 1 && atoi(argv[1]) > 0) { printf("%ld\n", (long)load(atoi(argv[1]), 600)); return 0; }
    if (!once && h) at_login(h);
    for (;;) {
        look(); check_ends(); if (!once) paper();
        for (k = 0; k < NWHO; k++) { struct who *w = &who[k]; OSStatus e;
            if (!w->name[0] || !w->pid || w->done || w->tries >= 8 || !access(off, F_OK) || (!once && time(0) < w->next)) continue;
            if (w->core && listed(w->name)) continue;
            e = load(w->pid, w->core ? 600 : 180); w->tries++; w->next = time(0) + 3 * w->tries;       /* it may be busy or still starting */
            if (!e) { w->done = 1; w->at = time(0); }
            /* 10.4 and 10.5 load the hook, but say that nobody answers the event */
            if (!once && (!e || e == errAEEventNotHandled) && w->pid != drawn && !strcmp(w->name, "Finder")) { drawn = w->pid; redraw(); }
            if (once || !e || w->tries == 8) { printf("%s (%d): %ld\n", w->name, (int)w->pid, (long)e); fflush(stdout); }
        }
        if (once) return 0;
        sleep(2);
    }
}
