/*
 * Classicus.app - starts and controls the Classic environment (Mac OS 9) on Mac OS X 10.5 PowerPC,
 * standing in for 10.4's Classic Startup and the Classic preference pane.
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

#define TBE_PATH @"/System/Library/CoreServices/Classic Startup.app/Contents/Resources/TruBlueEnvironment"
/* 10.4's own Classic Startup, patched to load libclassicus_ui.dylib (which starts TBE for it on 10.5): shows Apple's
   startup window with the Mac OS 9 startup screen, starts TBE and quits when Mac OS 9 is up. */
#define STARTUP_PATH @"/System/Library/CoreServices/Classic Startup.app/Contents/MacOS/Classic Startup.tiger"

@interface ClassicusController : NSObject {
    NSWindow *window;
    NSTextField *status;
    NSProgressIndicator *spinner;
    NSButton *startButton, *stopButton, *openButton; NSButton *finderButton; BOOL wantFinder;
    NSMutableSet *killed;
    NSMutableArray *pending;      /* paths waiting for Mac OS 9 to come up */
    BOOL declinedStart;
    unsigned lastAppCount, readyTicks; int frontChecks, quitWaiting;           /* the user said Cancel to "Warn before starting Classic" */
    NSTimer *timer;
    NSTextField *appsField;
    BOOL stopping, restartAfterStop, wasReady, startHidden, frontAgain, flushing, startupFront; NSDate *stopDeadline;
    NSTask *startup;              /* Classic Startup, while Classic starts */
    NSMutableDictionary *proxies; /* PSN -> NSTask of the Dock proxy for each running Mac OS 9 application */
}
- (void)openPaths:(NSArray *)paths;
- (void)showWindow;
- (void)frontAfterOpen:(NSArray *)arg;
@end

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
static pid_t RunningTBE(void)
{
    pid_t found = 0;
    FILE *p = popen("/bin/ps -axo pid=,ruid=,comm=", "r"); char line[1024];
    if (!p) return 0;
    while (fgets(line, sizeof line, p)) {
        int pid, uid; char cmd[900];
        if (sscanf(line, "%d %d %899[^\n]", &pid, &uid, cmd) == 3 && strstr(cmd, "TruBlueEnvironment") && (uid_t)uid == getuid()) found = pid;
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
@implementation ClassicusController

- (NSButton *)button:(NSString *)title action:(SEL)sel frame:(NSRect)r
{
    NSButton *b = [[[NSButton alloc] initWithFrame:r] autorelease];
    [b setTitle:title]; [b setBezelStyle:NSRoundedBezelStyle]; [b setTarget:self]; [b setAction:sel];
    [[window contentView] addSubview:b];
    return b;
}

- (void)buildWindow
{
    NSImageView *icon; NSImage *img;
    window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 420, 186)
                                         styleMask:NSTitledWindowMask | NSClosableWindowMask | NSMiniaturizableWindowMask
                                           backing:NSBackingStoreBuffered defer:NO];
    [window setTitle:@"Classic"]; [window setReleasedWhenClosed:NO]; [window center];
    icon = [[[NSImageView alloc] initWithFrame:NSMakeRect(20, 98, 64, 64)] autorelease];
    img = [[[NSImage alloc] initWithContentsOfFile:@"/System/Library/CoreServices/Classic Startup.app/Contents/Resources/Classic.icns"] autorelease];
    if (img) [icon setImage:img];
    [[window contentView] addSubview:icon];
    status = [[[NSTextField alloc] initWithFrame:NSMakeRect(100, 128, 300, 34)] autorelease];
    [status setEditable:NO]; [status setBordered:NO]; [status setDrawsBackground:NO];
    [status setFont:[NSFont boldSystemFontOfSize:13]];
    [[window contentView] addSubview:status];
    appsField = [[[NSTextField alloc] initWithFrame:NSMakeRect(100, 90, 300, 34)] autorelease];
    [appsField setEditable:NO]; [appsField setBordered:NO]; [appsField setDrawsBackground:NO];
    [appsField setFont:[NSFont systemFontOfSize:11]];
    [[window contentView] addSubview:appsField];
    spinner = [[[NSProgressIndicator alloc] initWithFrame:NSMakeRect(100, 106, 300, 16)] autorelease];
    [spinner setStyle:NSProgressIndicatorBarStyle]; [spinner setIndeterminate:YES]; [spinner setDisplayedWhenStopped:NO];
    [[window contentView] addSubview:spinner];
    finderButton = [self button:@"Open Mac OS 9 Finder Window" action:@selector(finderWindow:) frame:NSMakeRect(94, 48, 310, 32)];
    startButton = [self button:@"Start" action:@selector(start:) frame:NSMakeRect(94, 14, 100, 32)];
    stopButton  = [self button:@"Stop" action:@selector(stop:) frame:NSMakeRect(194, 14, 100, 32)];
    [self button:@"Setup\u2026" action:@selector(openSetup:) frame:NSMakeRect(4, 14, 90, 32)];
    openButton  = [self button:@"Open\u2026" action:@selector(openDocument:) frame:NSMakeRect(304, 14, 100, 32)];
}

- (void)refresh:(NSTimer *)t
{
    pid_t p = RunningTBE();
    BOOL ready = ClassicReady(), starting;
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
            if (fpid == p) [[NSWorkspace sharedWorkspace] launchApplication:@"Finder"];
        }
        lastAppCount = [names count];
    } else [appsField setStringValue:@""];
    if (stopping) {
        [status setStringValue:@"Classic is quitting applications\u2026"];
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
    if (ready && !startup && wantFinder) { wantFinder = NO; [self writeToFifo:@"!finderwin"]; }
}

- (void)launchTBE
{
    NSTask *task; BOOL window10_4;
    if (RunningTBE() || (startup && [startup isRunning])) return;
    if (!ClassicInstalled() || !MacOS9Installed()) { [pending removeAllObjects]; [self openSetup:nil]; return; }
    ChooseSystemFolderIfNone();
    [startup release]; startup = nil;
    /* no startup window when launched hidden (the pane's "Hide Classic while starting") */
    window10_4 = !startHidden && [[NSFileManager defaultManager] isExecutableFileAtPath:STARTUP_PATH];
    startHidden = NO;
    unlink([ReadyPath() fileSystemRepresentation]);
    task = [[[NSTask alloc] init] autorelease];
    [task setLaunchPath:window10_4 ? STARTUP_PATH : TBE_PATH];
    [task setStandardOutput:[NSFileHandle fileHandleWithNullDevice]];
    [task setStandardError:[NSFileHandle fileHandleWithNullDevice]];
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
        if (NSRunAlertPanel(@"The Mac OS 9 Finder is turned off.", @"Do you want to turn it on and open a window? It then also runs each time Classic starts. You can turn it off again in System Preferences > Classic > Advanced.", @"Turn On", @"Cancel", nil) != NSAlertDefaultReturn) return;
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
    if (NSRunAlertPanel(@"Force Classic to quit?", @"Open documents that are not saved will be lost.", @"Force Quit", @"Cancel", nil) != NSAlertDefaultReturn) return;
    stopping = NO; [self killTBE]; [self refresh:nil];
}
/* ---- Dock icons for Mac OS 9 applications (10.5 has no CPS child processes, so each gets a small proxy app) ---- */
/* The document types a Mac OS 9 application declares (its FREF resources), so its Dock icon accepts them when
   dropped. Rank None: the proxy is never picked as anyone's default application. */
static NSArray *DocTypesFor(NSString *path)
{
    NSMutableArray *types = [NSMutableArray array]; FSRef ref; ResFileRefNum rf; SInt16 saved = CurResFile(), i, n;
    if (path && !FSPathMakeRef((const UInt8 *)[path fileSystemRepresentation], &ref, NULL) && (rf = FSOpenResFile(&ref, fsRdPerm)) != -1) {
        UseResFile(rf); n = Count1Resources('FREF');
        for (i = 1; i <= n; i++) { Handle h = Get1IndResource('FREF', i); OSType t; char b[5];
            if (!h || GetHandleSize(h) < 4) continue;
            t = *(OSType *)*h; if (t == 'APPL' || t == 'fold' || t == 'disk') continue;
            b[0] = t >> 24; b[1] = t >> 16; b[2] = t >> 8; b[3] = t; b[4] = 0;
            { NSString *ts = [NSString stringWithCString:b encoding:NSMacOSRomanStringEncoding]; if (ts && ![types containsObject:ts]) [types addObject:ts]; } }
        CloseResFile(rf); UseResFile(saved);
    }
    if (![types count]) return [NSArray array];
    return [NSArray arrayWithObject:[NSDictionary dictionaryWithObjectsAndKeys:types, @"CFBundleTypeOSTypes",
        @"Viewer", @"CFBundleTypeRole", @"None", @"LSHandlerRank", @"Mac OS 9 document", @"CFBundleTypeName", nil]];
}
- (NSString *)proxyBundleFor:(NSArray *)app
{
    NSString *name = [app objectAtIndex:2], *creator = [app objectAtIndex:1];
    NSString *dir = [@"~/Library/Application Support/Classicus/Dock" stringByExpandingTildeInPath];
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
        if (frontAgain) { frontAgain = NO; frontChecks = 12; [self performSelector:@selector(frontCheck:) withObject:cmd afterDelay:0.5]; }
        return;
    }
    if (tries < 20) [self performSelector:@selector(frontAfterOpen:) withObject:[NSArray arrayWithObjects:paths, before, [NSNumber numberWithInt:tries + 1], nil] afterDelay:0.5];
}

- (IBAction)openDocument:(id)sender
{
    NSOpenPanel *op = [NSOpenPanel openPanel];
    [op setAllowsMultipleSelection:YES]; [op setTreatsFilePackagesAsDirectories:YES];
    [op setTitle:@"Open in Classic"];
    if ([op runModalForDirectory:@"/Applications (Mac OS 9)" file:nil types:nil] == NSOKButton) [self openPaths:[op filenames]];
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
    [NSApp setServicesProvider:self];
    system("/usr/bin/killall ClassicDockProxy >/dev/null 2>&1");   /* proxies of an earlier Classicus; remade below */
    { NSDistributedNotificationCenter *dc = [NSDistributedNotificationCenter defaultCenter];
      [dc addObserver:self selector:@selector(remoteStart:) name:@"com.classicus.start" object:nil];
      [dc addObserver:self selector:@selector(remoteStop:) name:@"com.classicus.stop" object:nil];
      [dc addObserver:self selector:@selector(remoteRestart:) name:@"com.classicus.restart" object:nil];
      [dc addObserver:self selector:@selector(remoteForceQuit:) name:@"com.classicus.forcequit" object:nil]; }
    timer = [[NSTimer scheduledTimerWithTimeInterval:1.0 target:self selector:@selector(refresh:) userInfo:nil repeats:YES] retain];
    [self refresh:nil];
    if ([[[NSProcessInfo processInfo] arguments] containsObject:@"-setup"] || !ClassicInstalled() || !MacOS9Installed()) [self openSetup:nil];
    else if (![[NSUserDefaults standardUserDefaults] boolForKey:@"DontStartAtLaunch"] && !declinedStart) {
        if (RunningTBE()) [self showWindow]; else [self launchTBE]; }
    startHidden = NO;
}
- (IBAction)openSetup:(id)sender { [window orderOut:nil]; [[SetupController shared] show]; }
- (void)showWindow { [NSApp activateIgnoringOtherApps:YES]; [window makeKeyAndOrderFront:nil]; }

- (BOOL)applicationShouldHandleReopen:(NSApplication *)app hasVisibleWindows:(BOOL)v
{   /* opened again while Classic runs: show the control window; otherwise just start Classic */
    if ([[SetupController shared] isOpen]) [[SetupController shared] show];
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
    [[file addItemWithTitle:@"Open Mac OS 9 Finder Window" action:@selector(finderWindow:) keyEquivalent:@"n"] setTarget:target];
    [[file addItemWithTitle:@"Start or Restart Classic" action:@selector(start:) keyEquivalent:@"r"] setTarget:target];
    [[file addItemWithTitle:@"Stop Classic" action:@selector(stop:) keyEquivalent:@""] setTarget:target];
    [[file addItemWithTitle:@"Force Classic to Quit" action:@selector(forceStop:) keyEquivalent:@""] setTarget:target];
    [file addItem:[NSMenuItem separatorItem]];
    [[file addItemWithTitle:@"Classicus Setup\u2026" action:@selector(openSetup:) keyEquivalent:@""] setTarget:target];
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
    [NSApplication sharedApplication];
    c = [[ClassicusController alloc] init];
    [NSApp setDelegate:c];
    /* Classicus has no Dock icon (LSUIElement), like Classic on 10.4. "defaults write net.classicus.Classicus ShowDockIcon -bool YES" gives it one. */
    if ([[NSUserDefaults standardUserDefaults] boolForKey:@"ShowDockIcon"]) { ProcessSerialNumber me = { 0, kCurrentProcess }; TransformProcessType(&me, kProcessTransformToForegroundApplication); }
    BuildMenus(c);
    [NSApp run];
    [pool release];
    return 0;
}
