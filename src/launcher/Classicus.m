/*
 * Classicus.app - starts and controls the Classic environment (Mac OS 9) on Mac OS X 10.5 PowerPC (and, built with
 * CLASSICUS_INTEL, on Mac OS X 10.6 Intel), standing in for 10.4's Classic Startup and the Classic preference pane.
 *
 *  - Starts TruBlueEnvironment (patched to load the Classicus shim) directly; 10.5 LaunchServices crashes
 *    when Classic Startup asks it to launch the Blue Box.
 *  - Opens Mac OS 9 applications and documents: drop them on the Dock icon, use File > Open, "Open With",
 *    or the "Open in Classic" service. Paths go to Classic through the shim's per-user FIFO.
 *  - Shows whether Classic is starting, running or stopped; stops (force quits) and restarts it.
 */
#import <Cocoa/Cocoa.h>
#import "Setup.h"
#include <Carbon/Carbon.h>
#include <unistd.h>
#include <stdlib.h>
#include <signal.h>
#include <fcntl.h>
#include <sys/stat.h>

#ifdef CLASSICUS_INTEL      /* everything is in the user's own Application Support folder; the engine (src/intel) starts TruBlueEnvironment */
#define TBE_PATH [Support() stringByAppendingPathComponent:@"Classic Startup.app/Contents/Resources/TruBlueEnvironment"]
#define STARTUP_PATH [Support() stringByAppendingPathComponent:@"Classic Startup.app/Contents/MacOS/Classic Startup"]
#define CSICON [Support() stringByAppendingPathComponent:@"Classic Startup.app/Contents/Resources/Classic.icns"]
#else
#define CSICON @"/System/Library/CoreServices/Classic Startup.app/Contents/Resources/Classic.icns"
#define TBE_PATH @"/System/Library/CoreServices/Classic Startup.app/Contents/Resources/TruBlueEnvironment"
/* 10.4's own Classic Startup, patched to load libclassicus_ui.dylib (which starts TBE for it on 10.5): shows Apple's
   startup window with the Mac OS 9 startup screen, starts TBE and quits when Mac OS 9 is up. */
#define STARTUP_PATH @"/System/Library/CoreServices/Classic Startup.app/Contents/MacOS/Classic Startup.tiger"
#endif

#ifdef CLASSICUS_INTEL
#define DISKROW 32
#else
#define DISKROW 0
#endif
#ifdef CLASSICUS_INTEL
static BOOL OnImage(void);
#endif
@interface ClassicusController : NSObject {
    int enlargeTo; BOOL enlargeRestart; NSButton *diskButton;       /* the disk image with Mac OS 9, once Classic has stopped: GB */
    NSWindow *window;
    NSTextField *status;
    NSProgressIndicator *spinner;
    NSButton *startButton, *stopButton, *openButton; NSButton *finderButton; BOOL wantFinder; NSPopUpButton *colorsPop; int colors;
    NSMutableSet *killed;
    NSMutableArray *pending;      /* paths waiting for Mac OS 9 to come up */
    BOOL declinedStart;
    unsigned lastAppCount, readyTicks; int frontChecks, quitWaiting;           /* the user said Cancel to "Warn before starting Classic" */
    NSTimer *timer;
    NSTextField *appsField;
    BOOL stopping, restartAfterStop, wasReady, startHidden, frontAgain, flushing, startupFront; NSDate *stopDeadline;
    NSTask *startup;              /* Classic Startup, while Classic starts */
#ifdef CLASSICUS_INTEL
    NSStatusItem *statusItem;
#endif
    NSMutableDictionary *proxies; /* PSN -> NSTask of the Dock proxy for each running Mac OS 9 application */
}
- (void)openPaths:(NSArray *)paths;
- (void)showWindow;
- (void)frontAfterOpen:(NSArray *)arg;
#ifdef CLASSICUS_INTEL
- (void)connect;
- (void)remotePrefs:(NSNotification *)n;
#endif
@end

#ifdef CLASSICUS_INTEL
static NSString *ListeningPath(void);
static BOOL Pref(NSString *k);
#endif
static NSString *FifoPath(void)  { return [NSString stringWithFormat:@"/tmp/classicus-%d.fifo", (int)getuid()]; }
static NSString *AppsPath(void)  { return [NSString stringWithFormat:@"/tmp/classicus-%d.apps", (int)getuid()]; }
/* running Mac OS 9 applications: array of {psn, creator, name, path} */
static NSArray *ClassicApps(void)
{
    NSMutableArray *a = [NSMutableArray array];
    NSString *s = [NSString stringWithContentsOfFile:AppsPath() encoding:NSMacOSRomanStringEncoding error:NULL];
    NSEnumerator *e = [[s componentsSeparatedByString:@"\n"] objectEnumerator]; NSString *l;
    while ((l = [e nextObject])) { NSMutableArray *f = [NSMutableArray arrayWithArray:[l componentsSeparatedByString:@"\t"]]; unsigned i;
        for (i = 2; i < [f count]; i++) {   /* the creator is MacRoman; name and path are UTF-8 (they come from a POSIX path) */
            NSString *u = [[[NSString alloc] initWithData:[[f objectAtIndex:i] dataUsingEncoding:NSMacOSRomanStringEncoding] encoding:NSUTF8StringEncoding] autorelease];
            if (u) [f replaceObjectAtIndex:i withObject:u]; }
        if ([f count] >= 3) [a addObject:f]; }
    return a;
}
static NSString *ReadyPath(void) { return [NSString stringWithFormat:@"/tmp/classicus-%d.ready", (int)getuid()]; }

/* pid of a running TruBlueEnvironment of this user, or 0 */
/* A program had changed the resolution when Classic ended (crashed, or was forced to quit): put it back. TruBlueEnvironment has left a note. */
static void RestoreModes(void)
{
    char p[64], l[200]; struct stat st; FILE *f; CGDisplayConfigRef c; int any = 0;
    snprintf(p, sizeof p, "/tmp/classicus-%d.modes", (int)getuid());
    if (lstat(p, &st) || !S_ISREG(st.st_mode) || st.st_uid != getuid() || !(f = fopen(p, "r"))) return;
    if (!CGBeginDisplayConfiguration(&c)) {
        while (fgets(l, sizeof l, f)) {
            unsigned d; int w, h, b; double r; boolean_t ex = 0; CFDictionaryRef m; CGRect now;
            if (sscanf(l, "%x %d %d %d %lf", &d, &w, &h, &b, &r) != 5 || !CGDisplayIsActive(d)) continue;
            now = CGDisplayBounds(d); if ((int)now.size.width == w && (int)now.size.height == h) continue;
            m = CGDisplayBestModeForParametersAndRefreshRate(d, b, w, h, r, &ex);
            if (m && ex && !CGConfigureDisplayMode(c, d, m)) { any = 1; NSLog(@"Classic ended while display %x was in another resolution: back to %d x %d", d, w, h); }
        }
        if (any) CGCompleteDisplayConfiguration(c, kCGConfigureForSession); else CGCancelDisplayConfiguration(c);
    }
    fclose(f); unlink(p);
}
static pid_t RunningTBE(void)
{
    pid_t found = 0;
    FILE *p = popen("/bin/ps -axww -o pid,ruid,command", "r"); char line[1024];
    if (!p) return 0;
    while (fgets(line, sizeof line, p)) {
        int pid, uid; char cmd[900];
        if (sscanf(line, "%d %d %899[^\n]", &pid, &uid, cmd) == 3 && strstr(cmd, "/Resources/TruBlueEnvironment") && !strstr(cmd, "/Resources/engine ") && !strstr(cmd, "/bin/") && (uid_t)uid == getuid()) found = pid;
    }
    pclose(p);
    return found;
}
BOOL ClassicRunning(void) { return RunningTBE() != 0; }
static BOOL ClassicReady(void)
{
    struct stat st;
    return RunningTBE() != 0 && stat([ReadyPath() fileSystemRepresentation], &st) == 0 && stat([FifoPath() fileSystemRepresentation], &st) == 0;
}

/* Mac OS 9 applications that must quit before Classic can stop: not the real Mac OS 9 Finder, which has nothing to save */
static int OpenApps(void)
{
    NSEnumerator *e = [ClassicApps() objectEnumerator]; NSArray *f; int n = 0;
    while ((f = [e nextObject])) if (!([[f objectAtIndex:1] isEqualToString:@"MACS"] && [f count] > 3 && [[[f objectAtIndex:3] lastPathComponent] isEqualToString:@"Finder"])) n++;
    return n;
}
static BOOL RealFinder(void)     /* "Use the Mac OS 9 Finder" in the Classic pane */
{
    CFPropertyListRef v; BOOL on;
    CFPreferencesSynchronize(CFSTR("com.apple.Classic"), kCFPreferencesCurrentUser, kCFPreferencesCurrentHost);
    v = CFPreferencesCopyValue(CFSTR("UseRealFinder"), CFSTR("com.apple.Classic"), kCFPreferencesCurrentUser, kCFPreferencesCurrentHost);
    on = v && ((CFGetTypeID(v) == CFBooleanGetTypeID() && CFBooleanGetValue(v)) || (CFGetTypeID(v) == CFNumberGetTypeID() && [(NSNumber *)v boolValue]));
    if (v) CFRelease(v);
    return on;
}
static void FinderToFront(void)     /* without the new window that opening it again would make */
{
    ProcessSerialNumber n = { 0, kNoProcess }; ProcessInfoRec i;
    for (;;) { if (GetNextProcess(&n)) break; memset(&i, 0, sizeof i); i.processInfoLength = sizeof i; if (!GetProcessInformation(&n, &i) && i.processSignature == 'MACS' && i.processType == 'FNDR') { SetFrontProcess(&n); return; } }
    [[NSWorkspace sharedWorkspace] launchApplication:@"Finder"];
}
@implementation ClassicusController

- (NSButton *)button:(NSString *)title action:(SEL)sel frame:(NSRect)r
{
    NSButton *b = [[[NSButton alloc] initWithFrame:r] autorelease];
    [b setTitle:title]; [b setBezelStyle:NSRoundedBezelStyle]; [b setTarget:self]; [b setAction:sel];
    [[window contentView] addSubview:b];
    return b;
}

/* how many colours Mac OS 9 has, for programs that want fewer than millions */
- (NSMenu *)colorsMenu
{
    static const struct { NSString *t; int bits; } c[] = { {@"Millions of Colors", 32}, {@"Thousands of Colors", 16}, {@"256 Colors", 8}, {@"16 Colors", 4}, {@"4 Grays", 2}, {@"Black and White", 1} };
    NSMenu *m = [[[NSMenu alloc] initWithTitle:@"Colors"] autorelease]; int i; NSMenuItem *it; [m setAutoenablesItems:NO];
    for (i = 0; i < 6; i++) { it = [m addItemWithTitle:c[i].t action:@selector(setColors:) keyEquivalent:@""]; [it setTarget:self]; [it setTag:c[i].bits]; }
    return m;
}
- (void)setColors:(id)s { colors = [s tag]; [self writeToFifo:[NSString stringWithFormat:@"!colors %d", colors]]; }
- (void)buildWindow
{
    NSImageView *icon; NSImage *img;
    window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 420, 250 + DISKROW)
                                         styleMask:NSTitledWindowMask | NSClosableWindowMask | NSMiniaturizableWindowMask
                                           backing:NSBackingStoreBuffered defer:NO];
    [window setTitle:@"Classic"]; [window setReleasedWhenClosed:NO]; [window center];
    icon = [[[NSImageView alloc] initWithFrame:NSMakeRect(20, 162 + DISKROW, 64, 64)] autorelease];
    img = [[[NSImage alloc] initWithContentsOfFile:CSICON] autorelease];
    if (img) [icon setImage:img];
    [[window contentView] addSubview:icon];
    status = [[[NSTextField alloc] initWithFrame:NSMakeRect(100, 192 + DISKROW, 300, 34)] autorelease];
    [status setEditable:NO]; [status setBordered:NO]; [status setDrawsBackground:NO];
    [status setFont:[NSFont boldSystemFontOfSize:13]];
    [[window contentView] addSubview:status];
    appsField = [[[NSTextField alloc] initWithFrame:NSMakeRect(100, 154 + DISKROW, 300, 34)] autorelease];
    [appsField setEditable:NO]; [appsField setBordered:NO]; [appsField setDrawsBackground:NO];
    [appsField setFont:[NSFont systemFontOfSize:11]];
    [[window contentView] addSubview:appsField];
    spinner = [[[NSProgressIndicator alloc] initWithFrame:NSMakeRect(100, 170 + DISKROW, 300, 16)] autorelease];
    [spinner setStyle:NSProgressIndicatorBarStyle]; [spinner setIndeterminate:YES]; [spinner setDisplayedWhenStopped:NO];
    [[window contentView] addSubview:spinner];
    finderButton = [self button:@"Open Mac OS 9 Finder Window" action:@selector(finderWindow:) frame:NSMakeRect(94, 112 + DISKROW, 310, 32)];
    [self button:@"Always Open Documents With\u2026" action:@selector(setDefault:) frame:NSMakeRect(94, 80 + DISKROW, 310, 32)];
    colorsPop = [[[NSPopUpButton alloc] initWithFrame:NSMakeRect(97, 51 + DISKROW, 304, 26) pullsDown:NO] autorelease]; [colorsPop setMenu:[self colorsMenu]]; [colorsPop setToolTip:@"What Mac OS 9 sees. Some old programs want 256 or 16 colors, or black and white."]; [[window contentView] addSubview:colorsPop];
#ifdef CLASSICUS_INTEL
    { NSEnumerator *e = [[[window contentView] subviews] objectEnumerator]; NSView *v; while ((v = [e nextObject])) [v setAutoresizingMask:NSViewMinYMargin]; }     /* they stay at the top when the row below goes away */
    diskButton = [self button:@"Mac OS 9 Disk Size\u2026" action:@selector(diskSize:) frame:NSMakeRect(94, 48, 310, 32)];
#endif
    startButton = [self button:@"Start" action:@selector(start:) frame:NSMakeRect(94, 14, 100, 32)];
    stopButton  = [self button:@"Stop" action:@selector(stop:) frame:NSMakeRect(194, 14, 100, 32)];
    [self button:@"Setup\u2026" action:@selector(openSetup:) frame:NSMakeRect(4, 14, 90, 32)];
    openButton  = [self button:@"Open\u2026" action:@selector(openDocument:) frame:NSMakeRect(304, 14, 100, 32)];
}

- (void)refresh:(NSTimer *)t
{
    pid_t p = RunningTBE();
    BOOL ready = ClassicReady(), starting;
    if (Away()) {      /* only Setup runs, which may have to stop the Classic that another Classicus started */
        if (stopping && (!p || OpenApps() == 0 || [stopDeadline timeIntervalSinceNow] < 0)) { stopping = NO; [self killTBE]; }
        return;
    }
    if (!p) RestoreModes();
    if (startup && ![startup isRunning]) {
        [startup release]; startup = nil;
        if (!p) [pending removeAllObjects];   /* Don't Start, Stop or an error: forget what was waiting for Classic */
    }
    starting = startup != nil || (p && !ready);
    if (startup && startupFront && [NSApp isActive]) {   /* its window, not (invisible) Classicus, belongs in front */
        ProcessSerialNumber sp;
        if (GetProcessForPID([startup processIdentifier], &sp) == noErr && SetFrontProcess(&sp) == noErr) startupFront = NO;
    }
    if (!p && !stopping) {   /* Classic ended (force quit from the pane, a crash): remove its control files */
        struct stat st;
        if (stat([ReadyPath() fileSystemRepresentation], &st) == 0) { unlink([ReadyPath() fileSystemRepresentation]); unlink([AppsPath() fileSystemRepresentation]); unlink([FifoPath() fileSystemRepresentation]); }
    }
    if (stopping) {
        if (!p) { stopping = NO; }
        else if (OpenApps() == 0 || [stopDeadline timeIntervalSinceNow] < 0) { stopping = NO; [self killTBE]; p = RunningTBE(); ready = NO; }
        if (!stopping && enlargeTo && !p) { [self performSelector:@selector(enlarge) withObject:nil afterDelay:1]; return; }
        if (!stopping && !restartAfterStop && [window isVisible]) [self performSelector:@selector(windowToFront) withObject:nil afterDelay:1.0];     /* the next application came forward as Classic ended */
        if (!stopping && restartAfterStop) { restartAfterStop = NO; [self launchTBE]; p = RunningTBE(); }
    }
    [self syncProxies:ready];
    if (!p && !startup) {   /* Mac OS 9's own Restart: the shim left a note as the old Classic ended */
        const char *note = [[NSString stringWithFormat:@"/tmp/classicus-%d.restart", getuid()] fileSystemRepresentation]; struct stat st;
        if (lstat(note, &st) == 0 && st.st_uid == getuid()) { BOOL fresh = time(0) - st.st_mtime < 60; unlink(note); if (fresh) { [self launchTBE]; return; } }
    }
    if (ready != wasReady) {   /* what 10.4's Classic posts; Classic.prefPane and Classic.menu listen for it */
        NSDistributedNotificationCenter *dc = [NSDistributedNotificationCenter defaultCenter];
        wasReady = ready;
        if (ready) {
#ifdef CLASSICUS_INTEL     /* the pane's startup options are for one start only */
            CFPreferencesSetValue(CFSTR("StartupKeys"), NULL, CFSTR("com.apple.Classic"), kCFPreferencesCurrentUser, kCFPreferencesCurrentHost);
            CFPreferencesSynchronize(CFSTR("com.apple.Classic"), kCFPreferencesCurrentUser, kCFPreferencesCurrentHost);
#endif
            [dc postNotificationName:@"AppleClassicRunning" object:@"com.apple.Classic" userInfo:nil deliverImmediately:YES];
            [dc postNotificationName:@"AppleClassicHelperQuitting" object:@"com.apple.Classic" userInfo:nil deliverImmediately:YES];
            /* Classic is up: get out of the way, as on 10.4 */
            [window orderOut:nil];
            if ([NSApp isActive] && ![pending count]) { [NSApp hide:nil]; [NSApp performSelector:@selector(unhideWithoutActivation) withObject:nil afterDelay:1.0]; }
        }
    }
    if (ready) {
        NSArray *apps = ClassicApps(); NSMutableArray *names = [NSMutableArray array]; NSEnumerator *e = [apps objectEnumerator]; NSArray *f;
        while ((f = [e nextObject])) [names addObject:[f objectAtIndex:2]];
        [appsField setStringValue:[names count] ? [@"Open: " stringByAppendingString:[names componentsJoinedByString:@", "]] : @"No Mac OS 9 applications are open."];
        /* the last Mac OS 9 application quit while Classic was in front: give the front to the Finder, as 10.4 does
           (otherwise TruBlueEnvironment stays frontmost with no menu bar of its own) */
        if (lastAppCount > 0 && [names count] == 0) {
            ProcessSerialNumber fp; pid_t fpid = 0;
            if (GetFrontProcess(&fp) == noErr) GetProcessPID(&fp, &fpid);
            if (fpid == p) FinderToFront();
        }
        lastAppCount = [names count];
    } else [appsField setStringValue:@""];
    if (stopping) {
        [status setStringValue:[stopDeadline timeIntervalSinceNow] > 108 ? @"Classic is quitting applications\u2026" : @"Still quitting. Press Stop again to force it."];
        [spinner startAnimation:nil];
    } else if (ready) {
        [status setStringValue:@"Classic is running."];
        [spinner stopAnimation:nil];
        /* wait until Classic Startup has quit (10 s at most): its quitting brings the previous application forward */
        if ([pending count] && !(startup && readyTicks++ < 10)) { readyTicks = 0; frontAgain = YES; NSArray *a = [[pending copy] autorelease]; [pending removeAllObjects]; flushing = YES; [self openPaths:a]; flushing = NO; }
    } else if (starting) {
        [status setStringValue:@"Classic is starting up\u2026"];
        [spinner startAnimation:nil];
    } else {
        [status setStringValue:@"Classic is not running."];
        [spinner stopAnimation:nil];
    }
    [startButton setTitle:p ? @"Restart" : @"Start"]; [startButton setEnabled:startup == nil];
    [stopButton setEnabled:p != 0]; [finderButton setEnabled:!stopping && !starting];
    if (!p) colors = 32; [colorsPop setEnabled:ready && !stopping]; if ([[colorsPop selectedItem] tag] != (colors ? colors : 32)) [colorsPop selectItemAtIndex:[colorsPop indexOfItemWithTag:colors ? colors : 32]];
    if (ready && !startup && wantFinder) { wantFinder = NO; [self writeToFifo:@"!finderwin"]; }
}

- (void)launchTBE
{
    NSTask *task; BOOL window10_4, startWasHidden = startHidden;
    if (RunningTBE() || (startup && [startup isRunning])) return;
#ifdef CLASSICUS_INTEL
    MountMacOS9();
#endif
    if (!ClassicInstalled() || Outdated() || !MacOS9Installed()) { [pending removeAllObjects]; [self openSetup:nil]; return; }
#ifdef CLASSICUS_INTEL
    MountMacOS9();
#else
    (void)startWasHidden;
#endif
    ChooseSystemFolderIfNone();
    {   NSString *l = ClassicLacksLanguage();      /* Classic would only say that it has no "translated versions of the files" and stop */
        static CFAbsoluteTime told;                /* a second request to start may have been waiting behind the alert */
        if (l) { [pending removeAllObjects]; startHidden = NO; if ([[SetupController shared] isOpen] || CFAbsoluteTimeGetCurrent() - told < 5) return;
            [NSApp activateIgnoringOtherApps:YES];
            if (NSRunAlertPanel([NSString stringWithFormat:@"Classic can't start with a %@ Mac OS 9 yet.", l], @"It needs its own %@ files too. Click Open Setup and choose the installation DVD of Mac OS X 10.4 Tiger for PowerPC Macs, or Disc 2 of its CDs. "
                "The discs can be in any language. Mac OS 9 will remain unmodified.", @"Open Setup", @"Cancel", nil, l) == NSAlertDefaultReturn) [self openSetup:nil];
            told = CFAbsoluteTimeGetCurrent(); return; } }
    [startup release]; startup = nil;
    /* no startup window when launched hidden (the pane's "Hide Classic while starting") */
    window10_4 = !startHidden && [[NSFileManager defaultManager] isExecutableFileAtPath:STARTUP_PATH];
    startHidden = NO;
    unlink([ReadyPath() fileSystemRepresentation]);
    task = [[[NSTask alloc] init] autorelease];
#ifdef CLASSICUS_INTEL
    {   NSString *res = [[NSBundle mainBundle] resourcePath], *conf = [Support() stringByAppendingPathComponent:@"shim.conf"], *lf = [@"~/Library/Logs/Classicus.log" stringByExpandingTildeInPath]; NSFileHandle *h;
        NSMutableDictionary *env = [NSMutableDictionary dictionaryWithDictionary:[[NSProcessInfo processInfo] environment]];
        if (![[NSFileManager defaultManager] fileExistsAtPath:conf]) conf = [res stringByAppendingPathComponent:@"shim.conf"];
        [env setObject:conf forKey:@"CLASSICUS_CONF"]; [env setObject:Pref(@"PresentG4") ? @"1" : @"0" forKey:@"CLASSICUS_G4"];
        [env setObject:[NSString stringWithFormat:@"%@/rhost.dylib:%@/libclassicus_tbeshim.dylib", res, res] forKey:@"CLASSICUS_LIBS"];
        if (window10_4) {   /* 10.4's own Classic Startup in Rosetta, with the shim that has it start the engine */
            [env setObject:[res stringByAppendingPathComponent:@"engine"] forKey:@"CLASSICUS_ENGINE"]; [env setObject:[res stringByAppendingPathComponent:@"libclassicus_ui.dylib"] forKey:@"DYLD_INSERT_LIBRARIES"];
            [task setLaunchPath:STARTUP_PATH];
        } else { [task setLaunchPath:[res stringByAppendingPathComponent:@"engine"]]; [task setArguments:[NSArray arrayWithObject:TBE_PATH]]; }
        [task setEnvironment:env];
        rename([lf fileSystemRepresentation], [[lf stringByReplacingOccurrencesOfString:@"Classicus.log" withString:@"Classicus (last time).log"] fileSystemRepresentation]);
        [[NSFileManager defaultManager] createFileAtPath:lf contents:[NSData data] attributes:nil];
        h = [NSFileHandle fileHandleForWritingAtPath:lf]; if (!h) h = [NSFileHandle fileHandleWithNullDevice];
        [task setStandardOutput:h]; [task setStandardError:h]; [task setStandardInput:[NSFileHandle fileHandleWithNullDevice]];
        if (!window10_4 && ([NSApp isActive] || !startWasHidden)) [self showWindow];
    }
#else
    [task setLaunchPath:window10_4 ? STARTUP_PATH : TBE_PATH];
    [task setStandardOutput:[NSFileHandle fileHandleWithNullDevice]];
    [task setStandardError:[NSFileHandle fileHandleWithNullDevice]];
#endif
    [[NSDistributedNotificationCenter defaultCenter] postNotificationName:@"AppleClassicStarting" object:@"com.apple.Classic" userInfo:nil deliverImmediately:YES];
    NS_DURING [task launch]; NS_HANDLER
        NSRunAlertPanel(@"Classic could not be started", @"%@", @"OK", nil, nil, [localException reason]);
    NS_ENDHANDLER
    if (window10_4 && [task isRunning]) startup = [task retain], startupFront = YES;
    [self refresh:nil];
}

- (void)killTBE
{
    pid_t p = RunningTBE(); int i;
    if (startup) { if ([startup isRunning]) [startup terminate]; [startup release]; startup = nil; }
    if (!p) return;
    kill(p, SIGTERM);
    for (i = 0; i < 50 && RunningTBE(); i++) usleep(100000);
    if (RunningTBE()) kill(p, SIGKILL);
    unlink([ReadyPath() fileSystemRepresentation]); unlink([AppsPath() fileSystemRepresentation]); unlink([FifoPath() fileSystemRepresentation]);
}

- (IBAction)start:(id)sender
{
    if (RunningTBE()) {
        if (NSRunAlertPanel(@"Restart Classic?", @"Mac OS 9 applications that are open will be quit without saving.", @"Restart", @"Cancel", nil) != NSAlertDefaultReturn) return;
        [self killTBE];
    }
    [self launchTBE];
}

/* a window of the real Mac OS 9 Finder; starts Classic and that Finder if they aren't running */
- (IBAction)finderWindow:(id)sender
{
    if (!RealFinder()) {      /* Mac OS 9 only lets it run with the setting on */
        [NSApp activateIgnoringOtherApps:YES];
        if (NSRunAlertPanel(@"The Mac OS 9 Finder is turned off.", @"Do you want to turn it on and open a window? It will run every time Classic starts. You can turn it off again in System Preferences > Classic > Advanced.", @"Turn On", @"Cancel", nil) != NSAlertDefaultReturn) return;
        CFPreferencesSetValue(CFSTR("UseRealFinder"), kCFBooleanTrue, CFSTR("com.apple.Classic"), kCFPreferencesCurrentUser, kCFPreferencesCurrentHost);
        CFPreferencesSynchronize(CFSTR("com.apple.Classic"), kCFPreferencesCurrentUser, kCFPreferencesCurrentHost);
    }
    if (ClassicReady() && !startup) [self writeToFifo:@"!finderwin"]; else { wantFinder = YES; [self launchTBE]; }
}
- (void)windowToFront { if ([window isVisible]) { [NSApp activateIgnoringOtherApps:YES]; [window makeKeyAndOrderFront:nil]; } }
- (IBAction)stop:(id)sender
{
    /* like the Classic pane's Stop: ask the Mac OS 9 applications to quit (they can ask to save), then stop the
       Blue Box once none is left, or after two minutes */
    if (stopping && [stopDeadline timeIntervalSinceNow] < 115) { [NSApp activateIgnoringOtherApps:YES]; [self forceStop:sender]; return; }     /* pressed again: an application doesn't quit, or Mac OS 9 hangs */
    if (ClassicReady() && OpenApps()) {
        [self writeToFifo:@"!quitapps"];
        stopping = YES; [stopDeadline release]; stopDeadline = [[NSDate dateWithTimeIntervalSinceNow:120] retain];
        [self refresh:nil];
        return;
    }
    [self killTBE];
    [self refresh:nil];
}
- (IBAction)forceStop:(id)sender
{
    /* the question goes away by itself when Classic ends in the meantime: while it is there, Classicus opens nothing */
    static BOOL asking; NSWindow *w; NSModalSession m; NSInteger r; if (asking || !RunningTBE()) { if (!asking) [self refresh:nil]; return; }
    asking = YES; w = NSGetAlertPanel(@"Force Classic to quit?", @"Open documents that are not saved will be lost.", @"Force Quit", @"Cancel", nil);
    [NSApp activateIgnoringOtherApps:YES]; m = [NSApp beginModalSessionForWindow:w];
    while ((r = [NSApp runModalSession:m]) == NSRunContinuesResponse && RunningTBE()) [[NSRunLoop currentRunLoop] runMode:NSModalPanelRunLoopMode beforeDate:[NSDate dateWithTimeIntervalSinceNow:.2]];
    [NSApp endModalSession:m]; [w orderOut:nil]; NSReleaseAlertPanel(w); asking = NO;
    if (r != NSAlertDefaultReturn) { [self refresh:nil]; return; }
    stopping = NO; [self killTBE]; [self refresh:nil];
}
/* ---- Dock icons for Mac OS 9 applications (10.5 has no CPS child processes, so each gets a small proxy app) ---- */
/* The document types a Mac OS 9 application declares (its FREF resources), so its Dock icon accepts them when
   dropped, and it is offered in Open With. Rank Alternate: Mac OS X applications come first unless the user chooses it. */
static NSArray *DocTypesFor(NSString *path)
{
    /* files made by Mac OS X mostly have no type: the name tells */
    static const struct { const char *type, *ext; } known[] = { {"TEXT","txt"}, {"TEXT","text"}, {"PICT","pict"}, {"PICT","pct"}, {"GIFf","gif"}, {"JPEG","jpg"}, {"JPEG","jpeg"}, {"TIFF","tif"}, {"TIFF","tiff"}, {"BMPf","bmp"}, {"BMP ","bmp"},
        {"PNGf","png"}, {"PNG ","png"}, {"MooV","mov"}, {"MooV","qt"}, {"RTF ","rtf"}, {"PDF ","pdf"}, {"EPSF","eps"}, {"AIFF","aif"}, {"AIFF","aiff"}, {"AIFC","aifc"}, {"WAVE","wav"}, {"Midi","mid"}, {"SIT!","sit"}, {"SITD","sit"}, {"SIT5","sit"}, {"SITx","sitx"},
        {"W6BN","doc"}, {"W8BN","doc"}, {"WDBN","doc"}, {"XLS8","xls"}, {"XLS5","xls"}, {"CWWP","cwk"}, {"8BPS","psd"}, {"MPG3","mp3"}, {"MPEG","mpg"}, {"SWFL","swf"}, {0,0} };
    NSMutableArray *exts = [NSMutableArray array]; int k;
    NSMutableArray *types = [NSMutableArray array]; FSRef ref; ResFileRefNum rf; SInt16 saved = CurResFile(), i, n;
    if (path && !FSPathMakeRef((const UInt8 *)[path fileSystemRepresentation], &ref, NULL) && (rf = FSOpenResFile(&ref, fsRdPerm)) != -1) {
        UseResFile(rf); n = Count1Resources('FREF');
        for (i = 1; i <= n; i++) { Handle h = Get1IndResource('FREF', i); OSType t; char b[5];
            if (!h || GetHandleSize(h) < 4) continue;
            t = *(OSType *)*h; /* the Resource Manager has swapped it on Intel */ if (t == 'APPL' || t == 'fold' || t == 'disk') continue;
            b[0] = t >> 24; b[1] = t >> 16; b[2] = t >> 8; b[3] = t; b[4] = 0;
            { NSString *ts = [NSString stringWithCString:b encoding:NSMacOSRomanStringEncoding]; if (ts && ![types containsObject:ts]) [types addObject:ts]; } }
        CloseResFile(rf); UseResFile(saved);
    }
    { NSArray *more = path ? [[[NSUserDefaults standardUserDefaults] dictionaryForKey:@"DocumentNames"] objectForKey:path] : nil; if (more) [exts addObjectsFromArray:more]; }   /* chosen by the user (setDefault:) */
    if (![types count] && ![exts count]) return [NSArray array];
    for (k = 0; known[k].type; k++) { NSString *x = [NSString stringWithUTF8String:known[k].ext]; if ([types containsObject:[NSString stringWithUTF8String:known[k].type]] && ![exts containsObject:x]) [exts addObject:x]; }
    return [NSArray arrayWithObject:[NSDictionary dictionaryWithObjectsAndKeys:types, @"CFBundleTypeOSTypes", exts, @"CFBundleTypeExtensions",
        @"Viewer", @"CFBundleTypeRole", @"Alternate", @"LSHandlerRank", @"Mac OS 9 document", @"CFBundleTypeName", nil]];
}
- (NSString *)proxyBundleFor:(NSArray *)app
{
    NSString *name = [app objectAtIndex:2], *creator = [app objectAtIndex:1];
    NSString *dir = [@"~/Library/Application Support/Classicus/Dock" stringByExpandingTildeInPath];
    if ([creator isEqualToString:@"MACS"] && [name isEqualToString:@"Finder"]) {     /* or 10.6 sends it what scripts tell application "Finder" */
        name = @"Mac OS 9 Finder"; [[NSFileManager defaultManager] removeItemAtPath:[dir stringByAppendingPathComponent:@"Finder.app"] error:NULL];
    }
    NSString *safe = [[name componentsSeparatedByString:@"/"] componentsJoinedByString:@"-"];
    NSString *b = [dir stringByAppendingPathComponent:[safe stringByAppendingPathExtension:@"app"]];
    NSString *exe = [b stringByAppendingPathComponent:@"Contents/MacOS/ClassicDockProxy"];
    NSString *src = [[[NSBundle mainBundle] resourcePath] stringByAppendingPathComponent:@"ClassicDockProxy"];
    NSFileManager *fm = [NSFileManager defaultManager];
    NSDictionary *have = [NSDictionary dictionaryWithContentsOfFile:[b stringByAppendingPathComponent:@"Contents/Info.plist"]];
    NSDictionary *srcAttr = [fm attributesOfItemAtPath:src error:NULL], *exeAttr = [fm attributesOfItemAtPath:exe error:NULL];
    if (!have || ![have objectForKey:@"ClassicusApplicationPath"] || !exeAttr || ![[srcAttr fileModificationDate] isEqualToDate:[exeAttr fileModificationDate]]) {
        NSMutableString *hex = [NSMutableString string]; const char *c = [creator cStringUsingEncoding:NSMacOSRomanStringEncoding]; int i;
        for (i = 0; c && c[i]; i++) [hex appendFormat:@"%02x", (unsigned char)c[i]];
        [fm createDirectoryAtPath:[b stringByAppendingPathComponent:@"Contents/MacOS"] withIntermediateDirectories:YES attributes:nil error:NULL];
        [[NSDictionary dictionaryWithObjectsAndKeys:
            DocTypesFor([app count] > 3 ? [app objectAtIndex:3] : nil), @"CFBundleDocumentTypes",
            [app count] > 3 ? [app objectAtIndex:3] : @"", @"ClassicusApplicationPath",
            name, @"CFBundleName", @"ClassicDockProxy", @"CFBundleExecutable", @"APPL", @"CFBundlePackageType",
            [@"net.classicus.dock." stringByAppendingString:hex], @"CFBundleIdentifier", @"6.0", @"CFBundleInfoDictionaryVersion",
            @"NSApplication", @"NSPrincipalClass", @"1.0", @"CFBundleVersion", nil]
            writeToFile:[b stringByAppendingPathComponent:@"Contents/Info.plist"] atomically:YES];
        [fm removeItemAtPath:exe error:NULL];
        [fm copyItemAtPath:src toPath:exe error:NULL];
        [fm setAttributes:[NSDictionary dictionaryWithObject:[srcAttr fileModificationDate] forKey:NSFileModificationDate] ofItemAtPath:exe error:NULL];
        LSRegisterURL((CFURLRef)[NSURL fileURLWithPath:b], true);
    }
    return exe;
}
- (void)syncProxies:(BOOL)ready
{
    NSArray *apps = ready ? ClassicApps() : [NSArray array]; NSMutableSet *live = [NSMutableSet set];
    NSEnumerator *e = [apps objectEnumerator]; NSArray *f; NSString *k;
    if (!proxies) proxies = [[NSMutableDictionary alloc] init];
    if ([[NSUserDefaults standardUserDefaults] boolForKey:@"NoDockIcons"]) apps = [NSArray array], e = [apps objectEnumerator];
    while ((f = [e nextObject])) {
        NSString *p = [f objectAtIndex:0]; NSTask *t = [proxies objectForKey:p];
        [live addObject:p];
        if (t && [t isRunning]) continue;
        if (t) {   /* it exited by itself (application quit); do not restart it. Ended by Force Quit: end the application too */
            if (([t terminationStatus] == SIGKILL || [t terminationStatus] == SIGTERM) && ![killed containsObject:p]) { if (!killed) killed = [[NSMutableSet alloc] init]; [killed addObject:p]; [self writeToFifo:[@"!kill " stringByAppendingString:p]]; }
            continue;
        }
        [killed removeObject:p];
        t = [[[NSTask alloc] init] autorelease];
        [t setLaunchPath:[self proxyBundleFor:f]];
        [t setArguments:[NSArray arrayWithObjects:@"-classicpsn", p, @"-path", [f count] > 3 ? [f objectAtIndex:3] : @"", nil]];
        NS_DURING [t launch]; [proxies setObject:t forKey:p]; NS_HANDLER NS_ENDHANDLER
    }
    e = [[proxies allKeys] objectEnumerator];
    while ((k = [e nextObject])) if (![live containsObject:k]) { NSTask *t = [proxies objectForKey:k]; if ([t isRunning]) [t terminate]; [proxies removeObjectForKey:k]; }
}
/* ---- commands from Classic.prefPane / Classic.menu (via the Classicus UI shim) ---- */
- (void)remoteStart:(NSNotification *)n { if (!RunningTBE()) [self launchTBE]; }
- (void)remoteStop:(NSNotification *)n { restartAfterStop = NO; [self stop:nil]; }
- (void)remoteRestart:(NSNotification *)n { if (!RunningTBE()) { [self launchTBE]; return; } restartAfterStop = YES; [self stop:nil]; if (!RunningTBE()) { restartAfterStop = NO; [self launchTBE]; } }
- (void)remoteForceQuit:(NSNotification *)n { stopping = NO; restartAfterStop = NO; [self killTBE]; [self refresh:nil]; }

/* Dock menu: the running Mac OS 9 applications (they have no Dock icons of their own on 10.5) */
- (NSMenu *)applicationDockMenu:(NSApplication *)app
{
    NSMenu *m = [[[NSMenu alloc] initWithTitle:@""] autorelease]; NSEnumerator *e = [ClassicApps() objectEnumerator]; NSArray *f;
    while ((f = [e nextObject])) { NSMenuItem *it = [m addItemWithTitle:[f objectAtIndex:2] action:@selector(bringToFront:) keyEquivalent:@""]; [it setTarget:self]; [it setRepresentedObject:[f objectAtIndex:0]]; }
    if ([m numberOfItems]) [m addItem:[NSMenuItem separatorItem]];
    [[m addItemWithTitle:@"Open Mac OS 9 Finder Window" action:@selector(finderWindow:) keyEquivalent:@""] setTarget:self];
    [[m addItemWithTitle:@"Open in Classic\u2026" action:@selector(openDocument:) keyEquivalent:@""] setTarget:self];
    return m;
}
- (IBAction)bringToFront:(id)sender { [self writeToFifo:[@"!front " stringByAppendingString:[sender representedObject]]]; }

- (BOOL)writeToFifo:(NSString *)path
{
    int fd = open([FifoPath() fileSystemRepresentation], O_WRONLY | O_NONBLOCK);
    NSData *d; BOOL ok;
    if (fd < 0) return NO;
    d = [[path stringByAppendingString:@"\n"] dataUsingEncoding:NSUTF8StringEncoding];
    ok = write(fd, [d bytes], [d length]) == (ssize_t)[d length];
    close(fd);
    return ok;
}

static BOOL WarnAtStartup(void)
{
    CFPropertyListRef v = CFPreferencesCopyValue(CFSTR("WarnAtStartup"), CFSTR("com.apple.Classic"), kCFPreferencesCurrentUser, kCFPreferencesCurrentHost);
    BOOL w = v && CFGetTypeID(v) == CFBooleanGetTypeID() && CFBooleanGetValue(v);
    if (v) CFRelease(v);
    return w;
}
static BOOL IsClassicApp(NSString *path)
{
    NSDictionary *a = [[NSFileManager defaultManager] fileAttributesAtPath:path traverseLink:YES];
    OSType t = [[a objectForKey:NSFileHFSTypeCode] unsignedLongValue];
    return ![[a fileType] isEqualToString:NSFileTypeDirectory] && (t == 'APPL' || t == 'appe' || t == 'APPC' || t == 'APPD');
}
- (void)openPaths:(NSArray *)paths
{
    NSEnumerator *e; NSString *p; NSArray *front = nil; unsigned napps = 0;
    for (e = [paths objectEnumerator]; (p = [e nextObject]); ) if (![p hasPrefix:@"!"] && IsClassicApp(p)) napps++;
    /* a Mac OS 9 application followed by documents = open those documents with that application (Open With, or
       documents dropped on its Dock icon). Several applications are just that; and what waited for Classic to start
       has been sorted out already. */
    if (!flushing && napps == 1 && [paths count] > 1 && ![[paths objectAtIndex:0] hasPrefix:@"!"] && IsClassicApp([paths objectAtIndex:0])) {
        NSMutableArray *cmds = [NSMutableArray array]; unsigned i;
        for (i = 1; i < [paths count]; i++) if (![[paths objectAtIndex:i] hasPrefix:@"!"])
            [cmds addObject:[NSString stringWithFormat:@"!openwith %@\t%@", [paths objectAtIndex:0], [paths objectAtIndex:i]]];
        front = [NSArray arrayWithObject:[paths objectAtIndex:0]];   /* for frontAfterOpen: the application to bring forward */
        paths = cmds;
    }
    e = [paths objectEnumerator];
    if (!ClassicReady()) {
        /* the Classic pane's "Warn before starting Classic" (com.apple.Classic WarnAtStartup, per host) */
        /* (Classic Startup asks this itself; this is for when it is missing) */
        if (!RunningTBE() && ![pending count] && WarnAtStartup() && ![[NSFileManager defaultManager] isExecutableFileAtPath:STARTUP_PATH]) {
            NSAlert *al = [[[NSAlert alloc] init] autorelease]; NSInteger r;
            [al setMessageText:@"Classic needs to start."];
            [al setInformativeText:@"The item you opened needs the Classic environment, which is not running. Do you want to start Classic now?"];
            [al addButtonWithTitle:@"Start"]; [al addButtonWithTitle:@"Cancel"];
            [NSApp activateIgnoringOtherApps:YES];
            r = [al runModal];
            if (r != NSAlertFirstButtonReturn) { declinedStart = YES; return; }
        }
        [pending addObjectsFromArray:paths];
        [self launchTBE];
        return;
    }
    {
        NSMutableArray *before = [NSMutableArray array]; NSEnumerator *ae = [ClassicApps() objectEnumerator]; NSArray *f;
        while ((f = [ae nextObject])) [before addObject:[f objectAtIndex:0]];
        while ((p = [e nextObject])) if (![self writeToFifo:p]) NSBeep();
        /* bring the Mac OS 9 application that opened them forward (instead of leaving Classicus in front) */
        [self performSelector:@selector(frontAfterOpen:) withObject:[NSArray arrayWithObjects:front ? front : paths, before, [NSNumber numberWithInt:0], nil] afterDelay:0.7];
    }
}
static NSString *CreatorOf(NSString *path)
{
    NSDictionary *a = [[NSFileManager defaultManager] fileAttributesAtPath:path traverseLink:YES];
    OSType c = [[a objectForKey:NSFileHFSCreatorCode] unsignedLongValue];
    char b[5] = { c >> 24, c >> 16, c >> 8, c, 0 };
    return c ? [NSString stringWithCString:b encoding:NSMacOSRomanStringEncoding] : nil;
}
/* Classic Startup's quitting can still bring the Finder forward just after the first application opened: put it back once */
#ifdef CLASSICUS_INTEL
- (void)frontStay:(NSString *)cmd
{
    ProcessSerialNumber fp; pid_t fpid = 0;
    if (GetFrontProcess(&fp) == noErr) GetProcessPID(&fp, &fpid);
    if (fpid == getpid() && ![window isKeyWindow]) [self writeToFifo:cmd];
    if (--frontChecks > 0) [self performSelector:_cmd withObject:cmd afterDelay:0.25];
}
#endif
- (void)frontCheck:(NSString *)cmd
{
    ProcessSerialNumber fp; pid_t fpid = 0;
    if (GetFrontProcess(&fp) == noErr) GetProcessPID(&fp, &fpid);
    if (fpid && fpid != RunningTBE()) [self writeToFifo:cmd];
    else if (--frontChecks > 0) [self performSelector:_cmd withObject:cmd afterDelay:0.25];
}
- (void)frontAfterOpen:(NSArray *)arg
{
    NSArray *paths = [arg objectAtIndex:0], *before = [arg objectAtIndex:1], *apps = ClassicApps(), *f;
    int tries = [[arg objectAtIndex:2] intValue]; NSString *hit = nil, *p; NSEnumerator *e;
    for (e = [apps objectEnumerator]; !hit && (f = [e nextObject]); )          /* the application itself */
        if ([f count] >= 4 && [paths containsObject:[f objectAtIndex:3]]) hit = [f objectAtIndex:0];
    for (e = [apps objectEnumerator]; !hit && (f = [e nextObject]); )          /* a newly launched application */
        if (![before containsObject:[f objectAtIndex:0]]) hit = [f objectAtIndex:0];
    if (!hit && tries >= 3) for (e = [paths objectEnumerator]; !hit && (p = [e nextObject]); ) {   /* the document's creator */
        NSString *c = CreatorOf(p); NSEnumerator *e2 = [apps objectEnumerator];
        while (c && !hit && (f = [e2 nextObject])) if ([[f objectAtIndex:1] isEqualToString:c]) hit = [f objectAtIndex:0];
    }
    if (hit) {
        NSString *cmd = [@"!front " stringByAppendingString:hit];
        [self writeToFifo:cmd];
#ifdef CLASSICUS_INTEL     /* some hide and show themselves as they start (Sherlock 2), which would leave Classicus in front */
        frontChecks = 24; [self performSelector:@selector(frontStay:) withObject:cmd afterDelay:0.5];
#endif
        if (frontAgain) { frontAgain = NO; frontChecks = 12; [self performSelector:@selector(frontCheck:) withObject:cmd afterDelay:0.5]; }
        return;
    }
    if (tries < 20) [self performSelector:@selector(frontAfterOpen:) withObject:[NSArray arrayWithObjects:paths, before, [NSNumber numberWithInt:tries + 1], nil] afterDelay:0.5];
}

static NSString *ClassicApplications(void)      /* where Open starts */
{
    NSEnumerator *e = [SystemFolders() objectEnumerator]; NSString *p, *a = @"/Applications (Mac OS 9)";
    if (![[NSFileManager defaultManager] fileExistsAtPath:a]) while ((p = [e nextObject])) { NSString *q = [[p stringByDeletingLastPathComponent] stringByAppendingPathComponent:@"Applications (Mac OS 9)"]; if ([[NSFileManager defaultManager] fileExistsAtPath:q]) return q; }
    return a;
}
- (IBAction)openDocument:(id)sender
{
    NSOpenPanel *op = [NSOpenPanel openPanel];
    [op setAllowsMultipleSelection:YES]; [op setTreatsFilePackagesAsDirectories:YES];
    [op setTitle:@"Open in Classic"];
    if ([op runModalForDirectory:ClassicApplications() file:nil types:nil] == NSOKButton) [self openPaths:[op filenames]];
}

/* File > Always Open Documents With: a Mac OS 9 application as the default application for a kind of document. Mac OS X itself doesn't offer
   Mac OS 9 applications any more (they are gray in Get Info > Open with > Other), so the application's stand-in, the one with its Dock icon, is chosen. */
- (IBAction)setDefault:(id)sender
{
    NSOpenPanel *op = [NSOpenPanel openPanel]; NSString *doc, *app, *ext, *creator, *kind = nil, *b; CFTypeRef uti = NULL; FSRef r; OSStatus e; NSMutableDictionary *d; NSMutableArray *names;
    [NSApp activateIgnoringOtherApps:YES];
    [op setAllowsMultipleSelection:NO]; [op setTreatsFilePackagesAsDirectories:NO]; [op setPrompt:@"Choose"]; [op setTitle:@"Choose a document of the kind you mean"]; [op setMessage:@"Choose a document of the kind that a Mac OS 9 application should open."];
    if ([op runModalForDirectory:nil file:nil types:nil] != NSOKButton) return;
    doc = [op filename]; ext = [doc pathExtension];
    [op setTreatsFilePackagesAsDirectories:YES]; [op setTitle:@"Choose the Mac OS 9 application"]; [op setMessage:[NSString stringWithFormat:@"Choose the Mac OS 9 application that should open documents like \u201c%@\u201d.", [doc lastPathComponent]]];
    for (;;) {
        if ([op runModalForDirectory:ClassicApplications() file:nil types:nil] != NSOKButton) return;
        app = [op filename]; creator = CreatorOf(app);
        NSDictionary *at = [[NSFileManager defaultManager] fileAttributesAtPath:app traverseLink:YES];
        if (creator && [[at fileType] isEqualToString:NSFileTypeRegular] && [[at objectForKey:NSFileHFSTypeCode] unsignedLongValue] == 'APPL') break;
        NSRunAlertPanel(@"That isn't a Mac OS 9 application.", @"\u201c%@\u201d can't be used for this. Choose another one.", @"OK", nil, nil, [app lastPathComponent]);
    }
    [op setMessage:@""]; [op setPrompt:nil];
    if (!FSPathMakeRef((const UInt8 *)[doc fileSystemRepresentation], &r, NULL)) LSCopyItemAttribute(&r, kLSRolesAll, kLSItemContentType, &uti);
    LSCopyKindStringForURL((CFURLRef)[NSURL fileURLWithPath:doc], (CFStringRef *)&kind);
    if (!uti) { NSRunAlertPanel(@"Mac OS X doesn't know what kind of document that is.", @"Give it a name with an extension and try again.", @"OK", nil, nil); return; }
    if (NSRunAlertPanel([NSString stringWithFormat:@"Always open documents like \u201c%@\u201d with %@?", [doc lastPathComponent], [app lastPathComponent]],
        @"This changes the default application for all documents of the kind \u201c%@\u201d%@. To change it back, choose another application in the document's Info window in the Finder, and click Change All.", @"Always Open", @"Cancel", nil,
        kind ? kind : @"Document", [ext length] ? [NSString stringWithFormat:@" with a name that ends in .%@", ext] : @"") != NSAlertDefaultReturn) { CFRelease(uti); [kind release]; return; }
    [kind release];
    if ([ext length]) {
        d = [NSMutableDictionary dictionaryWithDictionary:[[NSUserDefaults standardUserDefaults] dictionaryForKey:@"DocumentNames"]]; names = [NSMutableArray arrayWithArray:[d objectForKey:app]];
        if (![names containsObject:[ext lowercaseString]]) [names addObject:[ext lowercaseString]];
        [d setObject:names forKey:app]; [[NSUserDefaults standardUserDefaults] setObject:d forKey:@"DocumentNames"]; [[NSUserDefaults standardUserDefaults] synchronize];
    }
    b = [[[[self proxyBundleFor:[NSArray arrayWithObjects:@"", creator, [app lastPathComponent], app, nil]] stringByDeletingLastPathComponent] stringByDeletingLastPathComponent] stringByDeletingLastPathComponent];
    {   NSString *pl = [b stringByAppendingPathComponent:@"Contents/Info.plist"]; NSMutableDictionary *info = [NSMutableDictionary dictionaryWithContentsOfFile:pl];
        [info setObject:DocTypesFor(app) forKey:@"CFBundleDocumentTypes"]; [info writeToFile:pl atomically:YES]; LSRegisterURL((CFURLRef)[NSURL fileURLWithPath:b], true);
        e = LSSetDefaultRoleHandlerForContentType(uti, kLSRolesAll, (CFStringRef)[info objectForKey:@"CFBundleIdentifier"]); }
    CFRelease(uti);
    if (e) NSRunAlertPanel(@"The default application couldn't be changed.", @"Mac OS X reported error %d.", @"OK", nil, nil, (int)e);
}
/* NSServices: "Open in Classic" */
- (void)openInClassic:(NSPasteboard *)pb userData:(NSString *)ud error:(NSString **)err
{
    NSArray *files = [pb propertyListForType:NSFilenamesPboardType];
    if (files) [self openPaths:files];
}

- (void)application:(NSApplication *)app openFiles:(NSArray *)files
{
    if (!pending) pending = [[NSMutableArray alloc] init];
    [self openPaths:files];
    [app replyToOpenOrPrint:NSApplicationDelegateReplySuccess];
}

- (void)applicationWillFinishLaunching:(NSNotification *)n
{
    if (!pending) pending = [[NSMutableArray alloc] init];
    [self buildWindow];
}

- (void)applicationDidFinishLaunching:(NSNotification *)n
{
    startHidden = [NSApp isHidden];
    if (Away()) {
        timer = [[NSTimer scheduledTimerWithTimeInterval:1.0 target:self selector:@selector(refresh:) userInfo:nil repeats:YES] retain];
        startHidden = NO; [self openSetup:nil]; return;
    }
    [NSApp setServicesProvider:self];
    system("/usr/bin/killall ClassicDockProxy >/dev/null 2>&1");   /* proxies of an earlier Classicus; remade below */
    { NSDistributedNotificationCenter *dc = [NSDistributedNotificationCenter defaultCenter];
      [dc addObserver:self selector:@selector(remoteStart:) name:@"com.classicus.start" object:nil];
      [dc addObserver:self selector:@selector(remoteStop:) name:@"com.classicus.stop" object:nil];
      [dc addObserver:self selector:@selector(remoteRestart:) name:@"com.classicus.restart" object:nil];
      [dc addObserver:self selector:@selector(remoteForceQuit:) name:@"com.classicus.forcequit" object:nil]; }
    timer = [[NSTimer scheduledTimerWithTimeInterval:1.0 target:self selector:@selector(refresh:) userInfo:nil repeats:YES] retain];
    [self refresh:nil];
#ifdef CLASSICUS_INTEL
    ForgetClassicDomain(); MountMacOS9();
    {   NSArray *arg = [[NSProcessInfo processInfo] arguments]; BOOL login = [arg containsObject:@"-atlogin"];
        {   struct stat st; const char *f = [[NSString stringWithFormat:@"/tmp/classicus-%d.atlogin", (int)getuid()] UTF8String];      /* from the agent: 10.4 passes no arguments */
            if (!lstat(f, &st)) { if (st.st_uid == getuid() && time(NULL) - st.st_mtime < 180) login = YES; unlink(f); } }
        [[NSDistributedNotificationCenter defaultCenter] addObserver:self selector:@selector(remotePrefs:) name:@"com.classicus.prefs" object:nil];
        if (ClassicInstalled()) [self connect];
        [self remotePrefs:nil];
        [[NSData data] writeToFile:ListeningPath() atomically:NO];
        if ((login || [arg containsObject:@"-quiet"]) && ClassicInstalled()) {      /* opened by the pane, or at login */
            if (login && Pref(@"StartClassicAtLogin") && MacOS9Installed()) { startHidden = Pref(@"HideWhileStarting"); [self launchTBE]; }
            startHidden = NO; return;
        }
    }
#endif
    if ([[[NSProcessInfo processInfo] arguments] containsObject:@"-setup"] || !ClassicInstalled() || Outdated() || !MacOS9Installed()) [self openSetup:nil];
    else if (![[NSUserDefaults standardUserDefaults] boolForKey:@"DontStartAtLaunch"] && !declinedStart) {
        if (RunningTBE()) [self showWindow]; else [self launchTBE]; }
    startHidden = NO;
}
#ifdef CLASSICUS_INTEL
static NSString *ListeningPath(void) { return [NSString stringWithFormat:@"/tmp/classicus-%d.listening", (int)getuid()]; }
static BOOL Pref(NSString *k) { [[NSUserDefaults standardUserDefaults] synchronize]; return [[NSUserDefaults standardUserDefaults] boolForKey:k]; }
/* the Finder hook, the preference pane and the agent that looks after them: put this Classicus's in the user's Library */
- (void)connect
{
    NSTask *t = [[[NSTask alloc] init] autorelease];
    [t setLaunchPath:@"/bin/sh"]; [t setArguments:[NSArray arrayWithObjects:[[[NSBundle mainBundle] resourcePath] stringByAppendingPathComponent:@"classicus-intel"], @"connect", nil]];
    [t setStandardOutput:[NSFileHandle fileHandleWithNullDevice]]; [t setStandardError:[NSFileHandle fileHandleWithNullDevice]]; [t launch];
}
- (void)applicationWillTerminate:(NSNotification *)n { unlink([ListeningPath() fileSystemRepresentation]); }
- (void)remotePrefs:(NSNotification *)n     /* the pane changed a setting */
{
    BOOL on = Pref(@"ShowClassicMenu");
    if (n && ClassicInstalled()) [self connect];
    if (on && !statusItem) {
        NSImage *i = [[[NSImage alloc] initWithContentsOfFile:CSICON] autorelease]; NSMenu *m = [[[NSMenu alloc] initWithTitle:@"Classic"] autorelease];
        statusItem = [[[NSStatusBar systemStatusBar] statusItemWithLength:NSSquareStatusItemLength] retain];
        [i setScalesWhenResized:YES]; [i setSize:NSMakeSize(17, 17)]; if (i) [statusItem setImage:i]; else [statusItem setTitle:@"9"];
        [statusItem setHighlightMode:YES]; [statusItem setToolTip:@"Classic"]; [m setDelegate:(id)self]; [m setAutoenablesItems:NO]; [statusItem setMenu:m];
    } else if (!on && statusItem) { [[NSStatusBar systemStatusBar] removeStatusItem:statusItem]; [statusItem release]; statusItem = nil; }
}
static void AddFolder(NSMenu *m, NSString *dir, id target, int depth)      /* the Apple Menu Items folder, as in 10.4's Classic menu */
{
    NSEnumerator *e = [[[NSFileManager defaultManager] contentsOfDirectoryAtPath:dir error:NULL] objectEnumerator]; NSString *n; int k = 0;
    while ((n = [e nextObject]) && k < 60) {
        NSString *p = [dir stringByAppendingPathComponent:n]; BOOL d = NO; NSMenuItem *it; NSImage *i; FSRef r; FSCatalogInfo ci; Boolean isDir = false, was = false;
        if ([n hasPrefix:@"."] || [n hasPrefix:@"Icon\r"] || FSPathMakeRef((const UInt8 *)[p fileSystemRepresentation], &r, NULL) || FSGetCatalogInfo(&r, kFSCatInfoFinderInfo, &ci, NULL, NULL, NULL) || (((FileInfo *)ci.finderInfo)->finderFlags & kIsInvisible)) continue;
        if (FSResolveAliasFileWithMountFlags(&r, true, &isDir, &was, kResolveAliasFileNoUI) == noErr) d = isDir;
        it = [m addItemWithTitle:[n stringByReplacingOccurrencesOfString:@":" withString:@"/"] action:@selector(menuOpen:) keyEquivalent:@""]; k++;
        i = [[NSWorkspace sharedWorkspace] iconForFile:p]; [i setSize:NSMakeSize(16, 16)]; [it setImage:i]; [it setTarget:target]; [it setRepresentedObject:p];
        if (d && !was && depth) { NSMenu *sub = [[[NSMenu alloc] initWithTitle:n] autorelease]; [sub setAutoenablesItems:NO]; AddFolder(sub, p, target, depth - 1); if ([sub numberOfItems]) [it setSubmenu:sub]; }
    }
}
- (void)menuNeedsUpdate:(NSMenu *)m
{
    pid_t p = RunningTBE(); BOOL ready = ClassicReady(); NSDictionary *d; NSString *sf; NSMenuItem *it;
    while ([m numberOfItems]) [m removeItemAtIndex:0];
    [[m addItemWithTitle:stopping ? @"Classic is stopping" : ready ? (access([[NSString stringWithFormat:@"/tmp/classicus-%d.asleep", (int)getuid()] fileSystemRepresentation], F_OK) ? @"Classic is running" : @"Classic is sleeping") : p ? @"Classic is starting" : @"Classic is not running" action:nil keyEquivalent:@""] setEnabled:NO];
    [m addItem:[NSMenuItem separatorItem]];
    [[m addItemWithTitle:p ? @"Stop Classic" : @"Start Classic" action:p ? @selector(remoteStop:) : @selector(remoteStart:) keyEquivalent:@""] setTarget:self];
    if (p) { it = [m addItemWithTitle:@"Restart Classic" action:@selector(remoteRestart:) keyEquivalent:@""]; [it setTarget:self]; [it setEnabled:ready];
             [[m addItemWithTitle:@"Force Quit Classic" action:@selector(forceStop:) keyEquivalent:@""] setTarget:self]; }
    [m addItem:[NSMenuItem separatorItem]];
    d = [(id)CFPreferencesCopyValue(CFSTR("SystemFolder"), CFSTR("com.apple.Classic"), kCFPreferencesCurrentUser, kCFPreferencesCurrentHost) autorelease];
    sf = [d isKindOfClass:[NSDictionary class]] ? [d objectForKey:@"FullPath"] : nil;
    if (sf) { NSMenu *sub = [[[NSMenu alloc] initWithTitle:@""] autorelease]; [sub setAutoenablesItems:NO]; AddFolder(sub, FolderOfType(sf, 'amnu', @"Apple Menu Items"), self, 1);
              if ([sub numberOfItems]) [[m addItemWithTitle:@"Apple Menu Items" action:nil keyEquivalent:@""] setSubmenu:sub]; }
    if (ready) { NSMenu *cm = [self colorsMenu]; [[cm itemWithTag:colors ? colors : 32] setState:NSOnState]; [[m addItemWithTitle:@"Colors" action:nil keyEquivalent:@""] setSubmenu:cm]; }
    [[m addItemWithTitle:@"Open Mac OS 9 Finder Window" action:@selector(finderWindow:) keyEquivalent:@""] setTarget:self];
    [[m addItemWithTitle:@"Always Open Documents With\u2026" action:@selector(setDefault:) keyEquivalent:@""] setTarget:self];
    [[m addItemWithTitle:@"Open Classic Preferences\u2026" action:@selector(menuPane:) keyEquivalent:@""] setTarget:self];
}
- (void)menuOpen:(id)s { [self openPaths:[NSArray arrayWithObject:[s representedObject]]]; }
- (void)menuPane:(id)s { [[NSWorkspace sharedWorkspace] openFile:[@"~/Library/PreferencePanes/Classic.prefPane" stringByExpandingTildeInPath]]; }
/* File > Add/Remove Printer "Classicus Paper" */
- (int)tool:(NSArray *)a
{
    NSTask *t = [[[NSTask alloc] init] autorelease]; [t setLaunchPath:@"/bin/sh"]; [t setStandardInput:[NSFileHandle fileHandleWithNullDevice]];
    [t setArguments:[[NSArray arrayWithObject:[[[NSBundle mainBundle] resourcePath] stringByAppendingPathComponent:@"classicus-intel"]] arrayByAddingObjectsFromArray:a]]; [t launch]; [t waitUntilExit]; return [t terminationStatus];
}
- (BOOL)hasPaper { return [[NSFileManager defaultManager] fileExistsAtPath:[@"~/Library/LaunchAgents/net.classicus.paper.plist" stringByExpandingTildeInPath]]; }
- (BOOL)validateMenuItem:(NSMenuItem *)i
{
    if ([i action] == @selector(diskSize:)) return OnImage();
    if ([i action] == @selector(paper:)) [i setTitle:[self hasPaper] ? @"Remove Printer \u201cClassicus Paper\u201d" : @"Add Printer \u201cClassicus Paper\u201d"];
    return YES;
}
- (IBAction)paper:(id)s
{
    BOOL on = ![self hasPaper]; int r = [self tool:[NSArray arrayWithObjects:@"paper", on ? @"on" : @"off", nil]];
    if (on && r) NSRunAlertPanel(@"The printer couldn't be added.", @"Only a user who may administer this Mac can add printers.", @"OK", nil, nil);
    else if (on) NSRunAlertPanel(@"The printer \u201cClassicus Paper\u201d is ready.", @"Whatever you print on it becomes a PDF file in the folder \u201cClassicus Paper\u201d in Users/Shared, and opens in Preview. Mac OS 9 sees it the next time Classic starts.", @"OK", nil, nil);
}
/* File > Remove Classicus */
- (IBAction)removeAll:(id)s
{
    NSTask *t;
    [NSApp activateIgnoringOtherApps:YES];
    if (NSRunAlertPanel(@"Remove Classicus?", @"Classic stops. Its parts in your Library, and the disk image with Mac OS 9 and everything on it, go to the Trash. Then put Classicus itself in the Trash.", @"Cancel", @"Remove", nil) != NSAlertAlternateReturn) return;
    [self killTBE]; [self syncProxies:NO];
    t = [NSTask launchedTaskWithLaunchPath:@"/bin/sh" arguments:[NSArray arrayWithObjects:[[[NSBundle mainBundle] resourcePath] stringByAppendingPathComponent:@"classicus-intel"], @"remove", nil]]; [t waitUntilExit];
    if ([t terminationStatus]) { NSRunAlertPanel(@"Classicus couldn't be removed completely.", @"The disk with Mac OS 9 may be in use. Close what uses it and try again.", @"OK", nil, nil); return; }
    [NSApp terminate:nil];
}
#endif
#ifdef CLASSICUS_INTEL
/* the disk image with Mac OS 9 is made for 4 GB. It takes only the room of what is on it, so it can just as well be larger */
static NSString *DiskTool(NSString *a, NSString *b)     /* classicus-intel disk or enlarge; keeps the window alive meanwhile */
{
    NSTask *t = [[[NSTask alloc] init] autorelease]; NSPipe *p = [NSPipe pipe]; NSMutableArray *arg = [NSMutableArray arrayWithObjects:[[[NSBundle mainBundle] resourcePath] stringByAppendingPathComponent:@"classicus-intel"], a, nil]; NSString *c = ClassicSystemFolder(); if (!c && [SystemFolders() count]) c = [SystemFolders() objectAtIndex:0];
    NSMutableData *d = [NSMutableData data]; NSData *x; if (b) [arg addObject:b]; [arg addObject:c ? c : @"-"];
    [t setLaunchPath:@"/bin/sh"]; [t setArguments:arg]; [t setStandardOutput:p]; [t setStandardInput:[NSFileHandle fileHandleWithNullDevice]]; [t launch];
    if (b) while ([t isRunning]) [[NSRunLoop currentRunLoop] runMode:NSModalPanelRunLoopMode beforeDate:[NSDate dateWithTimeIntervalSinceNow:.1]];
    while ([(x = [[p fileHandleForReading] availableData]) length]) [d appendData:x];
    return [[[NSString alloc] initWithData:d encoding:NSUTF8StringEncoding] autorelease];
}
static NSTextField *Label(NSView *v, NSString *s, NSRect r, BOOL bold)
{
    NSTextField *f = [[[NSTextField alloc] initWithFrame:r] autorelease]; [f setEditable:NO]; [f setBordered:NO]; [f setDrawsBackground:NO]; [f setFont:bold ? [NSFont boldSystemFontOfSize:13] : [NSFont systemFontOfSize:11]]; [f setStringValue:s]; [v addSubview:f]; return f;
}
/* is Mac OS 9 on a disk image of Classicus, or on a disk of this Mac? */
static BOOL OnImage(void)
{
    static NSString *last; static BOOL yes; NSString *c = ClassicSystemFolder(); NSArray *a; NSTask *t;
    if (!c && [(a = SystemFolders()) count]) c = [a objectAtIndex:0]; if (![c hasPrefix:@"/Volumes/"]) return NO;
    if (last && [last isEqualToString:c]) return yes;
    t = [NSTask launchedTaskWithLaunchPath:@"/bin/sh" arguments:[NSArray arrayWithObjects:[[[NSBundle mainBundle] resourcePath] stringByAppendingPathComponent:@"classicus-intel"], @"image", c, nil]]; [t waitUntilExit];
    [last release]; last = [c copy]; yes = [t terminationStatus] == 0; return yes;
}
- (void)showDiskRow
{
    BOOL on = OnImage(); NSRect r = [window frame]; if (on == ![diskButton isHidden]) return;
    [diskButton setHidden:!on]; r.size.height += on ? DISKROW : -DISKROW; r.origin.y -= on ? DISKROW : -DISKROW; [window setFrame:r display:YES];
}
- (IBAction)diskSize:(id)sender
{
    NSString *o = DiskTool(@"disk", nil), *name; NSArray *w; int gb, mb, k, n = 0; NSPanel *panel; NSView *v; NSPopUpButton *pop; NSButton *b; NSImageView *im; static const int sizes[] = { 8, 16, 32, 64, 128, 256 }; NSRange r = [o rangeOfString:@"DISK "];
    [NSApp activateIgnoringOtherApps:YES];
    if (r.location == NSNotFound) { NSRunAlertPanel(@"Mac OS 9 isn't on a disk image.", @"It is on a disk of this Mac, and has all the room that the disk has.", @"OK", nil, nil); return; }
    o = [[o substringFromIndex:NSMaxRange(r)] stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]]; w = [o componentsSeparatedByString:@" "]; if ([w count] < 3) return;
    gb = [[w objectAtIndex:0] intValue]; mb = [[w objectAtIndex:1] intValue]; name = [[w subarrayWithRange:NSMakeRange(2, [w count] - 2)] componentsJoinedByString:@" "];
    panel = [[[NSPanel alloc] initWithContentRect:NSMakeRect(0, 0, 440, 176) styleMask:NSTitledWindowMask backing:NSBackingStoreBuffered defer:NO] autorelease]; [panel setReleasedWhenClosed:NO]; [panel setTitle:@"Mac OS 9 Disk Size"]; v = [panel contentView];
    im = [[[NSImageView alloc] initWithFrame:NSMakeRect(20, 92, 64, 64)] autorelease]; [im setImage:[[NSWorkspace sharedWorkspace] iconForFile:[@"/Volumes" stringByAppendingPathComponent:name]]]; [im setImageScaling:NSScaleProportionally]; [v addSubview:im];
    Label(v, [NSString stringWithFormat:@"\u201c%@\u201d has room for %d GB, and %.1f GB of it %@ free.", name, gb, mb / 1024.0, mb < 1126 && mb > 970 ? @"is" : @"are"], NSMakeRect(100, 122, 322, 34), YES);
    Label(v, @"It can be larger. On this Mac it takes only as much room as the files on it. Classic has to stop for this, and starts again afterwards.", NSMakeRect(100, 74, 322, 44), NO);
    Label(v, @"New size:", NSMakeRect(100, 50, 70, 16), NO);
    pop = [[[NSPopUpButton alloc] initWithFrame:NSMakeRect(166, 43, 110, 26) pullsDown:NO] autorelease]; for (k = 0; k < 6; k++) if (sizes[k] > gb) { [pop addItemWithTitle:[NSString stringWithFormat:@"%d GB", sizes[k]]]; [[pop lastItem] setTag:sizes[k]]; n++; } [v addSubview:pop];
    b = [[[NSButton alloc] initWithFrame:NSMakeRect(326, 12, 100, 32)] autorelease]; [b setBezelStyle:NSRoundedBezelStyle]; [b setTitle:@"Enlarge"]; [b setKeyEquivalent:@"\r"]; [b setTarget:NSApp]; [b setAction:@selector(stopModal)]; [b setEnabled:n > 0]; [v addSubview:b];
    b = [[[NSButton alloc] initWithFrame:NSMakeRect(226, 12, 100, 32)] autorelease]; [b setBezelStyle:NSRoundedBezelStyle]; [b setTitle:@"Cancel"]; [b setKeyEquivalent:@"\033"]; [b setTarget:NSApp]; [b setAction:@selector(abortModal)]; [v addSubview:b];
    [panel center]; k = [NSApp runModalForWindow:panel]; [panel orderOut:nil]; if (k == NSRunAbortedResponse || !n) return;
    enlargeTo = [[pop selectedItem] tag]; enlargeRestart = RunningTBE() != 0; if (enlargeRestart) [self stop:nil];
    if (!stopping) [self performSelector:@selector(enlarge) withObject:nil afterDelay:.5];
}
- (void)enlarge          /* Classic has stopped */
{
    int gb = enlargeTo; NSPanel *panel; NSProgressIndicator *bar; NSString *o; NSRange r; NSModalSession m; if (!gb) return; enlargeTo = 0;
    if (RunningTBE()) { NSRunAlertPanel(@"The disk wasn't enlarged.", @"Classic is still running.", @"OK", nil, nil); return; }
    panel = [[[NSPanel alloc] initWithContentRect:NSMakeRect(0, 0, 360, 84) styleMask:NSTitledWindowMask backing:NSBackingStoreBuffered defer:NO] autorelease]; [panel setReleasedWhenClosed:NO]; [panel setTitle:@"Mac OS 9 Disk Size"];
    Label([panel contentView], @"Enlarging the disk\u2026 This can take a few minutes.", NSMakeRect(18, 48, 324, 18), NO);
    bar = [[[NSProgressIndicator alloc] initWithFrame:NSMakeRect(20, 20, 320, 20)] autorelease]; [bar setIndeterminate:YES]; [bar setUsesThreadedAnimation:YES]; [[panel contentView] addSubview:bar]; [bar startAnimation:nil];
    [NSApp activateIgnoringOtherApps:YES]; [panel center]; m = [NSApp beginModalSessionForWindow:panel]; [NSApp runModalSession:m]; o = DiskTool(@"enlarge", [NSString stringWithFormat:@"%d", gb]); [NSApp endModalSession:m]; [panel orderOut:nil];
    r = [o rangeOfString:@"ERROR "]; if (r.location != NSNotFound || [o rangeOfString:@"DONE"].location == NSNotFound) NSRunAlertPanel(@"The disk wasn't enlarged.", @"%@", @"OK", nil, nil, r.location != NSNotFound ? [o substringFromIndex:NSMaxRange(r)] : @"The log \u201cClassicus Setup\u201d in Library, Logs has the details.");
    if (r.location == NSNotFound) { BOOL copied = [o rangeOfString:@"OLD "].location != NSNotFound; o = DiskTool(@"disk", nil); r = [o rangeOfString:@"DISK "]; if (r.location != NSNotFound) NSRunAlertPanel(@"The disk is larger now.", copied ? @"It has room for %d GB. The old disk image is in the Trash." : @"It has room for %d GB.", @"OK", nil, nil, [[o substringFromIndex:NSMaxRange(r)] intValue]); }
    if (enlargeRestart) [self launchTBE];
}
#endif
- (IBAction)openSetup:(id)sender { [window orderOut:nil]; [[SetupController shared] show]; }
- (void)showWindow {
#ifdef CLASSICUS_INTEL
    [self showDiskRow];
#endif
    [NSApp activateIgnoringOtherApps:YES]; [window makeKeyAndOrderFront:nil]; }

- (BOOL)applicationShouldHandleReopen:(NSApplication *)app hasVisibleWindows:(BOOL)v
{   /* opened again while Classic runs: show the control window; otherwise just start Classic */
    if (Away() || [[SetupController shared] isOpen]) [[SetupController shared] show];
    else if (RunningTBE() && !startup) [self showWindow]; else [self launchTBE];
    return NO;
}
/* Logging out, restarting or shutting down (loginwindow's quit event says why): let the Mac OS 9 applications quit first
   (they may ask to save), then stop Classic, as 10.4 does. An ordinary Quit leaves Classic running. */
- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication *)app
{
    NSTimer *t;
    if (quitWaiting) return NSTerminateLater;
    if ([[SetupController shared] isOpen] && ![[SetupController shared] mayQuit]) return NSTerminateCancel;
    if (!RunningTBE() || ![[[NSAppleEventManager sharedAppleEventManager] currentAppleEvent] attributeDescriptorForKeyword:'why?']) return NSTerminateNow;
    if (!ClassicReady() || !OpenApps()) { [self killTBE]; return NSTerminateNow; }
    [self writeToFifo:@"!quitapps"];
    quitWaiting = 1;
    t = [NSTimer timerWithTimeInterval:0.5 target:self selector:@selector(quitCheck:) userInfo:nil repeats:YES];
    [[NSRunLoop currentRunLoop] addTimer:t forMode:NSModalPanelRunLoopMode]; [[NSRunLoop currentRunLoop] addTimer:t forMode:NSDefaultRunLoopMode];
    return NSTerminateLater;
}
- (void)quitCheck:(NSTimer *)t
{
    BOOL gone = !RunningTBE() || !OpenApps();
    if (!gone && ++quitWaiting < 180) return;
    [t invalidate]; quitWaiting = 0;
    if (gone) [self killTBE];
    [NSApp replyToApplicationShouldTerminate:gone];
}
- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)app { return NO; }
@end

static void BuildMenus(id target)
{
    NSMenu *bar = [[NSMenu alloc] initWithTitle:@""], *appm = [[NSMenu alloc] initWithTitle:@"Classicus"], *file = [[NSMenu alloc] initWithTitle:@"File"];
    NSMenuItem *it;
    it = [bar addItemWithTitle:@"Classicus" action:nil keyEquivalent:@""]; [it setSubmenu:appm];
    [appm addItemWithTitle:@"About Classicus" action:@selector(orderFrontStandardAboutPanel:) keyEquivalent:@""];
    [appm addItem:[NSMenuItem separatorItem]];
    it = [appm addItemWithTitle:@"Services" action:nil keyEquivalent:@""]; { NSMenu *sm = [[NSMenu alloc] initWithTitle:@"Services"]; [it setSubmenu:sm]; [NSApp setServicesMenu:sm]; }
    [appm addItem:[NSMenuItem separatorItem]];
    [appm addItemWithTitle:@"Hide Classicus" action:@selector(hide:) keyEquivalent:@"h"];
    [appm addItemWithTitle:@"Quit Classicus" action:@selector(terminate:) keyEquivalent:@"q"];
    it = [bar addItemWithTitle:@"File" action:nil keyEquivalent:@""]; [it setSubmenu:file];
    [[file addItemWithTitle:@"Open in Classic\u2026" action:@selector(openDocument:) keyEquivalent:@"o"] setTarget:target];
    [[file addItemWithTitle:@"Always Open Documents With\u2026" action:@selector(setDefault:) keyEquivalent:@""] setTarget:target];
    [[file addItemWithTitle:@"Open Mac OS 9 Finder Window" action:@selector(finderWindow:) keyEquivalent:@"n"] setTarget:target];
    [[file addItemWithTitle:@"Start or Restart Classic" action:@selector(start:) keyEquivalent:@"r"] setTarget:target];
    [[file addItemWithTitle:@"Stop Classic" action:@selector(stop:) keyEquivalent:@""] setTarget:target];
    [[file addItemWithTitle:@"Force Classic to Quit" action:@selector(forceStop:) keyEquivalent:@""] setTarget:target];
    [file addItem:[NSMenuItem separatorItem]];
    [[file addItemWithTitle:@"Classicus Setup\u2026" action:@selector(openSetup:) keyEquivalent:@""] setTarget:target];
#ifdef CLASSICUS_INTEL
    [[file addItemWithTitle:@"Mac OS 9 Disk Size\u2026" action:@selector(diskSize:) keyEquivalent:@""] setTarget:target];
    [[file addItemWithTitle:@"Add Printer \u201cClassicus Paper\u201d" action:@selector(paper:) keyEquivalent:@""] setTarget:target];
    [[file addItemWithTitle:@"Remove Classicus\u2026" action:@selector(removeAll:) keyEquivalent:@""] setTarget:target];
#endif
    [file addItemWithTitle:@"Close Window" action:@selector(performClose:) keyEquivalent:@"w"];
    [NSApp setMainMenu:bar];
    if ([NSApp respondsToSelector:@selector(setAppleMenu:)]) [NSApp performSelector:@selector(setAppleMenu:) withObject:appm];
}

/* "open" hands on its environment. Opened from an installer that runs as root, TMPDIR is root's private folder; the
   Security framework can't make its temporary file there and fails (-60008) instead of asking for a password. */
static void OwnTemporaryFolder(void)
{
    const char *t = getenv("TMPDIR"); char d[PATH_MAX];
    if (t && !access(t, W_OK | X_OK)) return;
    if (confstr(_CS_DARWIN_USER_TEMP_DIR, d, sizeof d) && !access(d, W_OK | X_OK)) setenv("TMPDIR", d, 1); else unsetenv("TMPDIR");
}
int main(int argc, char **argv)
{
    OwnTemporaryFolder();
    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
    ClassicusController *c;
#ifndef CLASSICUS_INTEL
    SInt32 system = 0; Gestalt(gestaltSystemVersion, &system); if (system < 0x1050) return TigerMain();
#endif
    [NSApplication sharedApplication];
    c = [[ClassicusController alloc] init];
    [NSApp setDelegate:c];
#ifdef CLASSICUS_INTEL
    [[NSUserDefaults standardUserDefaults] registerDefaults:[NSDictionary dictionaryWithObject:[NSNumber numberWithBool:YES] forKey:@"PresentG4"]];
#endif
    /* Classicus has no Dock icon (LSUIElement), like Classic on 10.4. "defaults write net.classicus.Classicus ShowDockIcon -bool YES" gives it one. */
    if ([[NSUserDefaults standardUserDefaults] boolForKey:@"ShowDockIcon"]) { ProcessSerialNumber me = { 0, kCurrentProcess }; TransformProcessType(&me, kProcessTransformToForegroundApplication); }
    BuildMenus(c);
    [NSApp run];
    [pool release];
    return 0;
}
