/* The Classic preference pane for Mac OS X 10.6 on Intel, after Mac OS X 10.4's. That one is a PowerPC program, so this is a new
 * one with the same three tabs. It keeps Apple's settings (com.apple.Classic, per host), which TruBlueEnvironment reads itself;
 * Classicus.app does the starting and stopping. Built for 64 and 32 bit; installed in the user's own Library. */
#import <Cocoa/Cocoa.h>
#import <PreferencePanes/PreferencePanes.h>
#include <Carbon/Carbon.h>
#include "../../compat104.h"
#include <sys/param.h>
#include <sys/mount.h>
#include <sys/sysctl.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include "../../launcher/Folders.m"

#define CLASSIC CFSTR("com.apple.Classic")
#define OURS CFSTR("net.classicus.Classicus")
static NSString *Support(void) { return [@"~/Library/Application Support/Classicus" stringByExpandingTildeInPath]; }
static id Get(CFStringRef k) { CFPreferencesSynchronize(CLASSIC, kCFPreferencesCurrentUser, kCFPreferencesCurrentHost); return [(id)CFPreferencesCopyValue(k, CLASSIC, kCFPreferencesCurrentUser, kCFPreferencesCurrentHost) autorelease]; }
static void Set(CFStringRef k, id v) { CFPreferencesSetValue(k, (CFPropertyListRef)v, CLASSIC, kCFPreferencesCurrentUser, kCFPreferencesCurrentHost); CFPreferencesSynchronize(CLASSIC, kCFPreferencesCurrentUser, kCFPreferencesCurrentHost); }
static BOOL Yes(id v) { return [v respondsToSelector:@selector(boolValue)] && [v boolValue]; }
static BOOL Ours(CFStringRef k) { Boolean ok; CFPreferencesAppSynchronize(OURS); return CFPreferencesGetAppBooleanValue(k, OURS, &ok); }
static void SetOurs(CFStringRef k, BOOL v) { CFPreferencesSetAppValue(k, v ? kCFBooleanTrue : NULL, OURS); CFPreferencesAppSynchronize(OURS); }
static NSString *Tmp(const char *what) { return [NSString stringWithFormat:@"/tmp/classicus-%d.%s", (int)getuid(), what]; }

static pid_t Running(const char *name)     /* this user's process with that name (15 characters count) */
{
    int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_UID, getuid() }, i, n; size_t l = 0; struct kinfo_proc *k; pid_t p = 0;
    if (sysctl(mib, 4, NULL, &l, NULL, 0) || !(k = malloc(l += 8192))) return 0;
    if (!sysctl(mib, 4, k, &l, NULL, 0)) for (n = l / sizeof *k, i = 0; i < n; i++) if (!strncmp(k[i].kp_proc.p_comm, name, 15) /* 10.5 leaves out the 16th letter of a program under Rosetta */ && k[i].kp_proc.p_stat != SZOMB) p = k[i].kp_proc.p_pid;
    free(k); return p;
}
static BOOL Exists(NSString *p) { return access([p fileSystemRepresentation], F_OK) == 0; }
static BOOL Ready(void) { return Running("TruBlueEnvironment") && Exists(Tmp("ready")); }
static NSString *ClassicusApp(void)
{
    NSString *p = [[NSString stringWithContentsOfFile:[Support() stringByAppendingPathComponent:@"app-path"] encoding:NSUTF8StringEncoding error:NULL] stringByTrimmingCharactersInSet:[NSCharacterSet newlineCharacterSet]];
    return [p length] && Exists(p) ? p : [[NSWorkspace sharedWorkspace] absolutePathForAppBundleWithIdentifier:@"net.classicus.Classicus"];
}
/* have Classicus do something: start it if it isn't open, and tell it */
static BOOL Tell(NSString *what)
{
    if (!Running("Classicus")) {
        NSString *p = ClassicusApp(); FSRef r; int i;
        LSApplicationParameters ap = { 0, kLSLaunchDontSwitch, &r, NULL, NULL, (CFArrayRef)[NSArray arrayWithObject:@"-quiet"], NULL };
        if (!p || FSPathMakeRef((const UInt8 *)[p fileSystemRepresentation], &r, NULL) || LSOpenApplication(&ap, NULL)) {
            NSRunAlertPanel(@"Classicus can't be found.", @"Open Classicus once, so that it knows its place.", @"OK", nil, nil); return NO; }
        for (i = 0; i < 40 && !Exists(Tmp("listening")); i++) usleep(100000);
    }
    [[NSDistributedNotificationCenter defaultCenter] postNotificationName:[@"com.classicus." stringByAppendingString:what] object:nil userInfo:nil deliverImmediately:YES];
    return YES;
}
static void Fifo(const char *line) { int fd = open([Tmp("fifo") fileSystemRepresentation], O_WRONLY | O_NONBLOCK); if (fd >= 0) { write(fd, line, strlen(line)); close(fd); } }

/* ask Mac OS 9's Classic Support ('bevt'/'rver', 'rpri'), through the shim in TruBlueEnvironment. Off the main thread. */
static BOOL Ask(AEEventID what, AppleEvent *reply)
{
    static int seq; AEAddressDesc a; AppleEvent ev; ProcessSerialNumber psn = { 0, kCurrentProcess }; Size n; char *b; int i; BOOL ok = NO; NSData *d; int s = ++seq;
    NSString *q = [Tmp("aereq") stringByAppendingFormat:@"%d.%d", getpid(), s], *r = [Tmp("aerep") stringByAppendingFormat:@"%d.%d", getpid(), s];
    AECreateDesc(typeProcessSerialNumber, &psn, sizeof psn, &a); AECreateAppleEvent('bevt', what, &a, kAutoGenerateReturnID, kAnyTransactionID, &ev); AEDisposeDesc(&a);
    n = AESizeOfFlattenedDesc(&ev); b = malloc(n); i = AEFlattenDesc(&ev, b, n, &n); AEDisposeDesc(&ev); d = [NSData dataWithBytesNoCopy:b length:n];
    unlink([r fileSystemRepresentation]); if (i || ![d writeToFile:q atomically:NO]) return NO;
    Fifo([[NSString stringWithFormat:@"!aerelay %@\t%@\n", q, r] UTF8String]);
    for (i = 0; i < 70 && !Exists(r); i++) usleep(100000);
    usleep(50000); d = [NSData dataWithContentsOfFile:r];
    if ([d length] && AEUnflattenDesc([d bytes], reply) == noErr) ok = YES;
    unlink([q fileSystemRepresentation]); unlink([r fileSystemRepresentation]); return ok;
}
static NSString *Str(const AERecord *r, AEKeyword k)
{
    char b[512]; DescType t; Size n = 0;
    if (AEGetParamPtr(r, k, typeChar, &t, b, sizeof b, &n)) return nil;
    return [[[NSString alloc] initWithBytes:b length:MIN(n, (Size)sizeof b) encoding:NSMacOSRomanStringEncoding] autorelease];
}

static BOOL HasPaper(void) { return Exists([@"~/Library/LaunchAgents/net.classicus.paper.plist" stringByExpandingTildeInPath]) || Exists([Support() stringByAppendingPathComponent:@"classicus-paper"]); }   /* the second: 10.4 */
/* System Preferences of 10.4 is 595 points wide, whatever a pane wants */
static void Narrow(NSView *v, CGFloat k)
{
    NSEnumerator *e = [[v subviews] objectEnumerator]; NSView *s; NSRect r;
    while ((s = [e nextObject])) {
        r = [s frame]; r.origin.x = floorf(r.origin.x * k); r.size.width = ceilf(r.size.width * k); if ([s isKindOfClass:[NSButton class]] && [(NSButton *)s bezelStyle] == NSRoundedBezelStyle && r.size.width > 100) r.origin.x -= 2; [s setFrame:r];
        if ([s isKindOfClass:[NSScrollView class]]) { NSTableView *t = [(NSScrollView *)s documentView]; NSEnumerator *c = [[t tableColumns] objectEnumerator]; NSTableColumn *n; while ((n = [c nextObject])) [n setWidth:[n width] * k]; }
        else if ([s isKindOfClass:[NSControl class]] && [(NSControl *)s font] && [[(NSControl *)s font] pointSize] == 12) [(NSControl *)s setFont:[[NSFontManager sharedFontManager] convertFont:[(NSControl *)s font] toSize:11]];
        else if ([s isKindOfClass:[NSTextField class]]) [(NSControl *)s setFont:[NSFont systemFontOfSize:10]];
    }
}
static NSString *AppsFile(void) { NSString *t = [NSString stringWithContentsOfFile:Tmp("apps") encoding:NSUTF8StringEncoding error:NULL]; return t ? t : @""; }

@interface ClassicusPane : NSPreferencePane {
    NSTabView *tabs; NSTextField *status, *stopText, *restartText, *advText, *versions; NSTableView *folderTable, *procTable; NSArray *folders, *procs, *paths; NSString *verText;
    NSButton *startStop, *restart, *force, *atLogin, *hideIt, *warn, *menuBox, *finder9, *redirect, *hook, *g4, *paper, *advStart, *rebuild, *background; NSPopUpButton *option; NSSlider *sleep_; NSTextField *sleepText;
    NSTimer *timer; int state, asking, ticks;
}
@end
@implementation ClassicusPane
- (NSTextField *)text:(NSString *)s frame:(NSRect)r size:(CGFloat)z bold:(BOOL)b in:(NSView *)v
{
    NSTextField *t = [[[NSTextField alloc] initWithFrame:r] autorelease];
    [t setStringValue:s]; [t setEditable:NO]; [t setBordered:NO]; [t setDrawsBackground:NO]; [t setFont:b ? [NSFont boldSystemFontOfSize:z] : [NSFont systemFontOfSize:z]]; [[t cell] setWraps:YES]; [v addSubview:t]; return t;
}
- (NSButton *)button:(NSString *)s frame:(NSRect)r action:(SEL)a box:(BOOL)box in:(NSView *)v
{
    NSButton *b = [[[NSButton alloc] initWithFrame:r] autorelease];
    [b setTitle:s]; [b setTarget:self]; [b setAction:a]; [b setFont:[NSFont systemFontOfSize:box ? 12 : 13]];
    if (box) [b setButtonType:NSSwitchButton]; else [b setBezelStyle:NSRoundedBezelStyle];
    [v addSubview:b]; return b;
}
- (NSTableView *)table:(NSRect)r columns:(NSArray *)c in:(NSView *)v
{
    NSScrollView *s = [[[NSScrollView alloc] initWithFrame:r] autorelease]; NSTableView *t = [[[NSTableView alloc] initWithFrame:NSMakeRect(0, 0, r.size.width - 18, 60)] autorelease]; NSUInteger i;
    [s setHasVerticalScroller:YES]; [s setAutohidesScrollers:YES]; [s setBorderType:NSBezelBorder];
    for (i = 0; i + 1 < [c count]; i += 2) { NSTableColumn *k = [[[NSTableColumn alloc] initWithIdentifier:[NSNumber numberWithInt:i / 2]] autorelease];
        [[k headerCell] setStringValue:[c objectAtIndex:i]]; [k setWidth:[[c objectAtIndex:i + 1] floatValue]]; [k setEditable:NO]; [[k dataCell] setFont:[NSFont systemFontOfSize:11]]; [[k dataCell] setLineBreakMode:NSLineBreakByTruncatingMiddle]; [t addTableColumn:k]; }
    if ([c count] == 2) [t setHeaderView:nil];
    [t setRowHeight:15]; [t setDataSource:(id)self]; [t setDelegate:(id)self]; [s setDocumentView:t]; [v addSubview:s]; return t;
}
- (NSView *)tab:(NSString *)name
{
    NSTabViewItem *i = [[[NSTabViewItem alloc] initWithIdentifier:name] autorelease]; NSView *v = [[[NSView alloc] initWithFrame:[tabs contentRect]] autorelease];
    [i setLabel:name]; [i setView:v]; [tabs addTabViewItem:i]; return v;
}
- (NSView *)loadMainView
{
    NSView *m = [[[NSView alloc] initWithFrame:NSMakeRect(0, 0, 668, 420)] autorelease], *v; CGFloat W = 610;
    tabs = [[[NSTabView alloc] initWithFrame:NSMakeRect(13, 10, 642, 400)] autorelease]; [m addSubview:tabs];

    v = [self tab:@"Start/Stop"];
    [self text:@"Classic is an environment for running Mac OS 9 applications. It starts automatically when a Classic application is launched, or it can be started here." frame:NSMakeRect(10, 306, W, 32) size:12 bold:NO in:v];
    status = [self text:@"" frame:NSMakeRect(10, 268, W, 32) size:12 bold:YES in:v];
    [self text:@"Select a system folder for Classic:" frame:NSMakeRect(10, 244, 300, 17) size:12 bold:NO in:v];
    folderTable = [self table:NSMakeRect(13, 146, 290, 94) columns:[NSArray arrayWithObjects:@"", @"270", nil] in:v];
    [folderTable setTarget:self]; [folderTable setAction:@selector(pick:)];
    atLogin = [self button:@"Start Classic when you login" frame:NSMakeRect(318, 220, 290, 18) action:@selector(box:) box:YES in:v];
    hideIt = [self button:@"Hide Classic while starting" frame:NSMakeRect(338, 198, 270, 18) action:@selector(box:) box:YES in:v];
    warn = [self button:@"Warn before starting Classic" frame:NSMakeRect(318, 176, 290, 18) action:@selector(box:) box:YES in:v];
    menuBox = [self button:@"Show Classic status in menu bar" frame:NSMakeRect(318, 154, 290, 18) action:@selector(box:) box:YES in:v];
    startStop = [self button:@"Start" frame:NSMakeRect(7, 98, 118, 32) action:@selector(startStop:) box:NO in:v];
    stopText = [self text:@"" frame:NSMakeRect(130, 98, W - 125, 30) size:11 bold:NO in:v];
    restart = [self button:@"Restart" frame:NSMakeRect(7, 58, 118, 32) action:@selector(restart:) box:NO in:v];
    restartText = [self text:@"" frame:NSMakeRect(130, 58, W - 125, 30) size:11 bold:NO in:v];
    force = [self button:@"Force Quit" frame:NSMakeRect(7, 18, 118, 32) action:@selector(force:) box:NO in:v];
    [self text:@"Click to stop Classic immediately. All Classic applications will quit and any unsaved changes to open documents will be lost." frame:NSMakeRect(130, 18, W - 125, 30) size:11 bold:NO in:v];

    v = [self tab:@"Advanced"];
    [self text:@"Startup Options" frame:NSMakeRect(10, 318, 300, 17) size:12 bold:YES in:v];
    option = [[[NSPopUpButton alloc] initWithFrame:NSMakeRect(12, 286, 270, 26) pullsDown:NO] autorelease]; [option addItemsWithTitles:[NSArray arrayWithObjects:@"Turn Off Extensions", @"Open Extensions Manager", nil]];
    [option setTarget:self]; [option setAction:@selector(option:)]; [v addSubview:option];
    advStart = [self button:@"Start Classic" frame:NSMakeRect(290, 283, 140, 32) action:@selector(advanced:) box:NO in:v];
    advText = [self text:@"" frame:NSMakeRect(14, 262, W - 10, 17) size:11 bold:NO in:v];
    [self text:@"Other Options" frame:NSMakeRect(10, 226, 300, 17) size:12 bold:YES in:v];
    redirect = [self button:@"Use Mac OS 9 preferences from your home folder" frame:NSMakeRect(14, 202, 400, 18) action:@selector(box:) box:YES in:v];
    finder9 = [self button:@"Use the Mac OS 9 Finder" frame:NSMakeRect(14, 180, 400, 18) action:@selector(box:) box:YES in:v];
    hook = [self button:@"Open Mac OS 9 applications and documents from the Finder and the Dock" frame:NSMakeRect(14, 158, 500, 18) action:@selector(box:) box:YES in:v];
    g4 = [self button:@"Give Mac OS 9 a PowerPC G4 processor with AltiVec (otherwise a G3)" frame:NSMakeRect(14, 136, 500, 18) action:@selector(box:) box:YES in:v];
    paper = [self button:@"Have a printer \u201cClassicus Paper\u201d, which makes PDF files" frame:NSMakeRect(14, 114, 500, 18) action:@selector(box:) box:YES in:v];
    [self text:@"Put Classic to sleep when it is inactive for:" frame:NSMakeRect(10, 86, 290, 17) size:12 bold:NO in:v];
    sleep_ = [[[NSSlider alloc] initWithFrame:NSMakeRect(290, 82, 210, 24)] autorelease]; [sleep_ setMinValue:2]; [sleep_ setMaxValue:61]; [sleep_ setTarget:self]; [sleep_ setAction:@selector(slide:)]; [v addSubview:sleep_];
    sleepText = [self text:@"" frame:NSMakeRect(508, 86, 100, 17) size:12 bold:NO in:v];
    rebuild = [self button:@"Rebuild Desktop\u2026" frame:NSMakeRect(7, 38, 160, 32) action:@selector(rebuild:) box:NO in:v];
    [self text:@"Rebuild the desktop if Mac OS 9 documents open in the wrong application or show the wrong icon. This can be done while Classic is running." frame:NSMakeRect(172, 36, W - 170, 32) size:11 bold:NO in:v];

    v = [self tab:@"Memory/Versions"];
    [self text:@"Active Applications" frame:NSMakeRect(10, 318, 300, 17) size:12 bold:YES in:v];
    procTable = [self table:NSMakeRect(13, 130, 610, 184) columns:[NSArray arrayWithObjects:@"Application", @"380", @"Memory", @"200", nil] in:v]; [procTable setUsesAlternatingRowBackgroundColors:YES];
    background = [self button:@"Show background applications" frame:NSMakeRect(13, 106, 300, 18) action:@selector(box:) box:YES in:v];
    versions = [self text:@"" frame:NSMakeRect(10, 10, W, 84) size:12 bold:NO in:v];
    { SInt32 sys = 0; Gestalt(gestaltSystemVersion, &sys); if (sys < 0x1050) {
        CGFloat k = 595.0 / 668; int i; for (i = 0; i < [tabs numberOfTabViewItems]; i++) Narrow([[tabs tabViewItemAtIndex:i] view], k);
        [m setFrameSize:NSMakeSize(595, 420)]; [tabs setFrame:NSMakeRect(11, 10, 573, 400)]; } }
    [self setMainView:m]; return m;
}
- (void)dealloc { [timer invalidate]; [folders release]; [procs release]; [paths release]; [verText release]; [super dealloc]; }

- (void)findFolders:(id)x      /* its own thread: disks may be asleep */
{ NSAutoreleasePool *p = [[NSAutoreleasePool alloc] init]; NSArray *a = SystemFolders(); [self performSelectorOnMainThread:@selector(gotFolders:) withObject:a waitUntilDone:NO]; [p release]; }
- (void)gotFolders:(NSArray *)a
{
    NSMutableArray *t = [NSMutableArray array]; NSEnumerator *e = [a objectEnumerator]; NSString *p, *c = ChosenSystemFolder(); NSUInteger i;
    while ((p = [e nextObject])) [t addObject:[NSString stringWithFormat:@"%@: %@ (%@)", Volume(p), [p lastPathComponent], VersionText(SystemVersion(p))]];
    [paths release]; paths = [a retain]; [folders release]; folders = [t retain]; [folderTable reloadData];
    i = c ? [paths indexOfObject:c] : NSNotFound; if (i != NSNotFound) [folderTable selectRowIndexes:[NSIndexSet indexSetWithIndex:i] byExtendingSelection:NO];
}
- (void)willSelect
{
    id n = Get(CFSTR("IntervalUntilSleep")); int m = n ? [n intValue] : 5;
    [atLogin setState:Ours(CFSTR("StartClassicAtLogin"))]; [hideIt setState:Ours(CFSTR("HideWhileStarting"))]; [menuBox setState:Ours(CFSTR("ShowClassicMenu"))];
    [paper setState:HasPaper()];
    { Boolean ok; BOOL v = CFPreferencesGetAppBooleanValue(CFSTR("PresentG4"), OURS, &ok); [g4 setState:!ok || v]; }
    [warn setState:Yes(Get(CFSTR("WarnAtStartup")))]; [redirect setState:Yes([(id)CFPreferencesCopyAppValue(CFSTR("ClassicRedirectUserFolders"), CLASSIC) autorelease])];
    [hook setState:!Exists([Support() stringByAppendingPathComponent:@"hook.off"])]; [background setState:Yes(Get(CFSTR("ShowBackgroundProcs")))];
    [sleep_ setIntValue:m <= 1 ? 61 : m]; [self showSleep]; [self option:nil]; state = -1; ticks = 0;
    [NSThread detachNewThreadSelector:@selector(findFolders:) toTarget:self withObject:nil];
    [timer invalidate]; timer = [NSTimer scheduledTimerWithTimeInterval:1 target:self selector:@selector(tick:) userInfo:nil repeats:YES]; [self tick:nil];
}
- (void)didUnselect { [timer invalidate]; timer = nil; }
- (void)tick:(NSTimer *)t
{
    BOOL run = Running("TruBlueEnvironment") != 0, ready = run && Exists(Tmp("ready")); int s = ready ? 2 : run ? 1 : 0; NSString *c = ChosenSystemFolder(), *where;
    where = c ? [NSString stringWithFormat:@" using folder \u201c%@\u201d on volume \u201c%@\u201d", [c lastPathComponent], Volume(c)] : @"";
    [status setStringValue:s == 2 ? [NSString stringWithFormat:Exists(Tmp("asleep")) ? @"Classic is sleeping%@." : @"Classic is running%@.", where] : s == 1 ? [NSString stringWithFormat:@"Classic is starting%@.", where] : c || [paths count] ? @"Classic is not running." : @"There is no volume with a Mac OS 9 system folder for Classic to use."];
    [finder9 setState:Yes(Get(CFSTR("UseRealFinder")))];
    if (s != state) { state = s; ticks = 0;
        [startStop setTitle:run ? @"Stop" : @"Start"]; [restart setEnabled:s == 2]; [force setEnabled:run]; [folderTable setEnabled:!run]; [redirect setEnabled:!run];
        [stopText setStringValue:run ? @"Click to quit your Classic applications and stop Classic. You can save changes to your open documents before the applications quit." : @"Click to start the Classic environment."];
        [restartText setStringValue:s == 2 ? @"Click to quit your Classic applications and restart Classic. You can save changes to your open documents before the applications quit." : @"Restart is not available until Classic is running."];
        [advStart setTitle:run ? @"Restart Classic" : @"Start Classic"];
        if (!run) { [procs release]; procs = nil; [procTable reloadData]; [versions setStringValue:@"Classic is not running."]; }
    }
    if (ready && !asking && [[[tabs selectedTabViewItem] identifier] isEqualToString:@"Memory/Versions"] && ticks++ % 5 == 0) { asking = 1; [NSThread detachNewThreadSelector:@selector(askThread:) toTarget:self withObject:nil]; }
}
- (void)askThread:(id)x
{
    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init]; NSMutableDictionary *d = [NSMutableDictionary dictionary]; AppleEvent r; AEDesc o;
    if (Ask('rver', &r)) {
        if (AEGetParamDesc(&r, keyDirectObject, typeWildCard, &o)) o = r; else AEDisposeDesc(&r);
        { NSString *a = Str(&o, 'mosv'), *b = Str(&o, 'csv '), *c = Str(&o, 'ev  '), *e = Str(&o, 'tbev');
          [d setObject:[NSString stringWithFormat:@"Mac OS version: %@\nClassic Support version: %@\nClassic Enabler version: %@\n%@", a ? a : @"?", b ? b : @"?", c ? c : @"?", e ? e : @""] forKey:@"v"]; }
        AEDisposeDesc(&o);
    }
    if (Ask('rpri', &r)) {
        NSMutableArray *a = [NSMutableArray array]; long n = 0, i;
        if (!AEGetParamDesc(&r, 'rpri', typeAEList, &o)) {
            AECountItems(&o, &n);
            for (i = 1; i <= n; i++) { AERecord it; AEKeyword k; if (AEGetNthDesc(&o, i, typeWildCard, &k, &it)) continue;
                { NSMutableArray *f = [NSMutableArray array]; long c = 0, j; AECountItems(&it, &c);
                  for (j = 1; j <= c; j++) { char b[256]; Size z = 0; DescType t = 0; SInt32 num = 0; AEDesc one; if (AEGetNthDesc(&it, j, typeWildCard, &k, &one)) continue;
                      if (one.descriptorType == typeChar || one.descriptorType == typeUnicodeText || one.descriptorType == typeUTF8Text) { AEGetNthPtr(&it, j, typeChar, &k, &t, b, sizeof b, &z); [f addObject:[[[NSString alloc] initWithBytes:b length:MIN(z, 255) encoding:NSMacOSRomanStringEncoding] autorelease]]; }
                      else if (!AEGetNthPtr(&it, j, typeSInt32, &k, &t, &num, 4, &z)) [f addObject:[NSNumber numberWithInt:num]];
                      AEDisposeDesc(&one); }
                  if ([f count]) [a addObject:f]; }
                AEDisposeDesc(&it); }
            AEDisposeDesc(&o);
        }
        [d setObject:a forKey:@"p"]; AEDisposeDesc(&r);
    }
    [self performSelectorOnMainThread:@selector(answer:) withObject:d waitUntilDone:NO]; [pool release];
}
- (void)answer:(NSDictionary *)d
{
    asking = 0; if (!Ready()) return;
    if ([d objectForKey:@"v"]) [versions setStringValue:[d objectForKey:@"v"]];
    if ([d objectForKey:@"p"]) { [procs release]; procs = [[d objectForKey:@"p"] retain]; [procTable reloadData]; }
}
- (NSArray *)shown      /* the applications; Classic Support and other background programs aren't in Classicus's list of them */
{
    NSMutableArray *a = [NSMutableArray array]; NSEnumerator *e = [procs objectEnumerator]; NSArray *f;
    NSString *apps = [@"\n" stringByAppendingString:AppsFile()];
    while ((f = [e nextObject])) if ([background state] || [apps rangeOfString:[NSString stringWithFormat:@"\t%@\t", [f objectAtIndex:0]]].length) [a addObject:f];
    return a;
}
- (NSInteger)numberOfRowsInTableView:(NSTableView *)t { return t == folderTable ? [folders count] : [[self shown] count]; }
- (id)tableView:(NSTableView *)t objectValueForTableColumn:(NSTableColumn *)c row:(NSInteger)r
{
    NSArray *f; NSEnumerator *e; id x; NSMutableArray *n;
    if (t == folderTable) return [folders objectAtIndex:r];
    f = [[self shown] objectAtIndex:r]; n = [NSMutableArray array];
    if ([[c identifier] intValue] == 0) { for (e = [f objectEnumerator]; (x = [e nextObject]); ) if ([x isKindOfClass:[NSString class]]) return x; return @""; }
    for (e = [f objectEnumerator]; (x = [e nextObject]); ) if ([x isKindOfClass:[NSNumber class]]) [n addObject:x];
    if ([n count] < 2) return @"";
    { double total = [[n objectAtIndex:0] doubleValue], used = total - [[n objectAtIndex:1] doubleValue]; if (used < 0) used = 0;
      return total >= 1048576 ? [NSString stringWithFormat:@"%.1f / %.1f MB", used / 1048576, total / 1048576] : [NSString stringWithFormat:@"%.0f / %.0f KB", used / 1024, total / 1024]; }
}
- (void)pick:(id)s { NSInteger r = [folderTable selectedRow]; if (r >= 0 && r < (NSInteger)[paths count]) { UseSystemFolder([paths objectAtIndex:r]); [self tick:nil]; } }

- (void)startStop:(id)s { if (Running("TruBlueEnvironment")) Tell(@"stop"); else { Set(CFSTR("StartupKeys"), nil); Tell(@"start"); } }
- (void)restart:(id)s { Set(CFSTR("StartupKeys"), nil); Tell(@"restart"); }
- (void)force:(id)s
{
    if (NSRunAlertPanel(@"Force Classic to stop immediately?", @"Click Force Quit to stop Classic immediately. All Classic applications will quit and any unsaved changes to open documents will be lost.", @"Cancel", @"Force Quit", nil) == NSAlertAlternateReturn) Tell(@"forcequit");
}
/* start with keys held down: Mac OS 9 looks at them as it starts. Classicus takes them away again when Classic is up. */
- (void)startWith:(NSArray *)keys { Set(CFSTR("StartupKeys"), keys); Tell(Running("TruBlueEnvironment") ? @"restart" : @"start"); }
- (void)option:(id)s { [advText setStringValue:[option indexOfSelectedItem] ? @"Open the Extensions Manager as Classic starts or restarts." : @"Start or restart Classic with extensions off."]; }
- (void)advanced:(id)s { [self startWith:[NSArray arrayWithObject:[NSNumber numberWithInt:[option indexOfSelectedItem] ? 0x31 : 0x38]]]; }     /* Space, Shift */
- (void)rebuild:(id)s      /* the desktop databases are Classicus's own on 10.6 (desktop.c), so nothing has to restart */
{
    NSAlert *a = [NSAlert alertWithMessageText:@"Rebuild the desktop of which disk?" defaultButton:@"Rebuild" alternateButton:@"Cancel" otherButton:nil informativeTextWithFormat:@"Classic will look for this disk's Mac OS 9 applications and their icons again. Comments will not be modified."];
    NSPopUpButton *pop = [[[NSPopUpButton alloc] initWithFrame:NSMakeRect(0, 0, 260, 26) pullsDown:NO] autorelease]; NSString *c = ChosenSystemFolder(), *v; NSEnumerator *e = [[[NSWorkspace sharedWorkspace] mountedLocalVolumePaths] objectEnumerator]; int i; NSMutableArray *p = [NSMutableArray array];
    while ((v = [e nextObject])) { struct statfs f;
        if (statfs([v fileSystemRepresentation], &f) || strcmp(f.f_fstypename, "hfs") || [v isEqualToString:@"/net"] || [v isEqualToString:@"/home"]) continue;
        [p addObject:v]; [[pop menu] addItemWithTitle:[[NSFileManager defaultManager] displayNameAtPath:v] action:nil keyEquivalent:@""];
        if (c && ![v isEqualToString:@"/"] && [c hasPrefix:[v stringByAppendingString:@"/"]]) [pop selectItemAtIndex:[p count] - 1];
    }
    if ([a respondsToSelector:@selector(setAccessoryView:)]) [a setAccessoryView:pop];
    else { [pop setFrame:NSMakeRect(20, 16, 170, 26)]; [[[a window] contentView] addSubview:pop]; }      /* 10.4 */
    if ([a runModal] != NSAlertDefaultReturn || (i = [pop indexOfSelectedItem]) < 0) return;
    v = [p objectAtIndex:i];
    if (Ready()) Fifo([[NSString stringWithFormat:@"!rebuild %@\n", v] UTF8String]);
    else {      /* when Classic opens the disk next */
        NSString *d = [Support() stringByAppendingPathComponent:@"Desktop"]; mkdir([d fileSystemRepresentation], 0755);
        [[v stringByAppendingString:@"\n"] writeToFile:[d stringByAppendingPathComponent:@"rebuild"] atomically:YES encoding:NSUTF8StringEncoding error:NULL];
        NSRunAlertPanel(@"The desktop will be rebuilt when Classic starts.", @"", @"OK", nil, nil);
    }
}
- (void)showSleep { int m = [sleep_ intValue]; [sleepText setStringValue:m > 60 ? @"Never" : [NSString stringWithFormat:@"%d minutes", m]]; }
- (void)slide:(id)s { int m = [sleep_ intValue]; [self showSleep]; Set(CFSTR("IntervalUntilSleep"), [NSNumber numberWithInt:m > 60 ? 1 : m]); }       /* 1 is what 10.4 takes for Never */
- (void)box:(NSButton *)b
{
    BOOL on = [b state] == NSOnState; id v = on ? (id)kCFBooleanTrue : nil;
    if (b == atLogin) SetOurs(CFSTR("StartClassicAtLogin"), on);
    else if (b == hideIt) SetOurs(CFSTR("HideWhileStarting"), on);
    else if (b == menuBox) { SetOurs(CFSTR("ShowClassicMenu"), on); if (on || Running("Classicus")) Tell(@"prefs"); }
    else if (b == paper) {
        NSString *t = [ClassicusApp() stringByAppendingPathComponent:@"Contents/Resources/classicus-intel"]; NSTask *k = [[[NSTask alloc] init] autorelease];
        [k setLaunchPath:@"/bin/sh"]; [k setArguments:[NSArray arrayWithObjects:t ? t : @"", @"paper", on ? @"on" : @"off", nil]]; [k setStandardOutput:[NSFileHandle fileHandleWithNullDevice]]; [k setStandardError:[NSFileHandle fileHandleWithNullDevice]];
        [k launch]; [k waitUntilExit]; [paper setState:HasPaper()];
        if (on != HasPaper()) NSRunAlertPanel(@"The printer couldn\u2019t be added.", @"Only a user who may administer this Mac can add printers.", @"OK", nil, nil);
        else if (on && Ready()) NSRunAlertPanel(@"The printer \u201cClassicus Paper\u201d is ready.", @"What you print on it becomes a PDF file in the folder \u201cClassicus Paper\u201d in Users/Shared, and opens in Preview. Mac OS 9 sees it the next time Classic starts.", @"OK", nil, nil);
    }
    else if (b == g4) { CFPreferencesSetAppValue(CFSTR("PresentG4"), on ? NULL : kCFBooleanFalse, OURS); CFPreferencesAppSynchronize(OURS);
        if (Running("TruBlueEnvironment")) NSRunAlertPanel(@"Change will take effect after Classic is restarted.", @"", @"OK", nil, nil); }
    else if (b == warn) Set(CFSTR("WarnAtStartup"), v);
    else if (b == background) { Set(CFSTR("ShowBackgroundProcs"), v); [procTable reloadData]; }
    else if (b == finder9) { Set(CFSTR("UseRealFinder"), v); if (Ready()) Fifo(on ? "!finder on\n" : "!finder off\n"); }
    else if (b == redirect) { CFPreferencesSetAppValue(CFSTR("ClassicRedirectUserFolders"), (CFPropertyListRef)v, CLASSIC); CFPreferencesAppSynchronize(CLASSIC); }
    else if (b == hook) { NSString *p = [Support() stringByAppendingPathComponent:@"hook.off"]; if (on) unlink([p fileSystemRepresentation]); else [[NSData data] writeToFile:p atomically:NO]; if (on) Tell(@"prefs"); }
}
@end
