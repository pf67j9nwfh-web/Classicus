/* Classicus Setup: guides through what Classicus needs that isn't part of it - Apple's Classic environment from a Mac OS X
 * 10.4 Tiger disc, disc image, disk or Tiger Export, and a Mac OS 9 System Folder - and installs it.
 * Opens by itself when Classic isn't installed yet, and from Classicus's window at any time. The work is done by
 * classicus-tiger and, as root, classicus-setup guided (PowerPC), or classicus-intel. It runs from the disk image just as well as from the
 * Applications folder: installing puts Classicus there if it isn't in it. */
#import "Setup.h"
#include <sys/param.h>
#include <sys/mount.h>
#include <Security/Authorization.h>
#include <unistd.h>

#ifdef CLASSICUS_INTEL
#define BIN(n) [[[NSBundle mainBundle] resourcePath] stringByAppendingPathComponent:n]
#define KIT BIN(@"Tiger Export Kit")
#define MACNAME @"this Mac"
#define OS9PLACE @"a disk of its own or this Mac's startup disk"
#define LOGFILE [@"~/Library/Logs/Classicus Setup.log" stringByExpandingTildeInPath]
NSString *Support(void) { return [@"~/Library/Application Support/Classicus" stringByExpandingTildeInPath]; }
#else
/* the parts for /Library/Classicus are in Classicus.app */
#define PARTS [[[NSBundle mainBundle] resourcePath] stringByAppendingPathComponent:@"PowerPC/Classicus"]
#define BIN(n) [PARTS stringByAppendingPathComponent:@"bin/" n]
#define KIT [[[NSBundle mainBundle] resourcePath] stringByAppendingPathComponent:@"Tiger Export Kit"]
#define MACNAME @"this Mac"
#define OS9PLACE @"this Mac's startup disk"
#define LOGFILE @"/var/log/classicus_install.log"
#define CSAPP @"/System/Library/CoreServices/Classic Startup.app/Contents/"
#endif
#define THISAPP [[NSBundle mainBundle] bundlePath]
static NSString *kSites[][2] = {
    { @"Internet Archive: disc, 3.7 GB", @"http://archive.org/details/macos9installdisc" },
    { @"Macintosh Repository: packages", @"http://www.macintoshrepository.org/1262-mac-os-9-2-2-classic-multilingual-dvd-installer-for-panther-and-tiger" } };      /* http: Safari of these systems can't open today's https pages */
enum { WELCOME, TIGER, MACOS9, INSTALL, DONE, NPAGES };
static NSString *kNames[NPAGES] = { @"Welcome", @"Tiger", @"Mac OS 9", @"Install", @"Done" };

BOOL ClassicInstalled(void)
{
    NSFileManager *fm = [NSFileManager defaultManager];
#ifdef CLASSICUS_INTEL
    return [fm fileExistsAtPath:[Support() stringByAppendingPathComponent:@"Classic Startup.app/Contents/Resources/TruBlueEnvironment.orig"]];
#else
    return [fm fileExistsAtPath:CSAPP @"MacOS/Classic Startup.tiger"] && [fm fileExistsAtPath:CSAPP @"Resources/TruBlueEnvironment.orig"];
#endif
}
/* Not where it stays: opened from the disk image, or a copy somewhere else. Then only Setup runs, and installing puts it into the Applications folder. */
BOOL Away(void)
{
    static int away = -1; NSString *p = THISAPP; struct statfs f;
    if (away >= 0) return away;
#ifdef CLASSICUS_INTEL
    {   NSString *was = [[NSString stringWithContentsOfFile:[Support() stringByAppendingPathComponent:@"app-path"]] stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];
        away = (!statfs([p fileSystemRepresentation], &f) && (f.f_flags & MNT_RDONLY)) || !([p hasPrefix:@"/Applications/"] || [p hasPrefix:[@"~/Applications/" stringByExpandingTildeInPath]] || [p isEqualToString:was]); }
#else
    (void)f; away = ![p isEqualToString:@"/Applications/Classicus.app"];
#endif
    return away;
}
/* This Classicus is another version than its parts in /Library, after it was replaced in the Applications folder. (On Intel "connect" sees to that.) */
BOOL Outdated(void)
{
#ifdef CLASSICUS_INTEL
    return NO;
#else
    NSData *a = [NSData dataWithContentsOfFile:[PARTS stringByAppendingPathComponent:@"version"]], *b = [NSData dataWithContentsOfFile:@"/Library/Classicus/version"];
    return a && ![a isEqualToData:b];
#endif
}
#ifdef CLASSICUS_INTEL
/* Snow Leopard has Rosetta only after someone installed it */
BOOL LacksRosetta(void)
{
    SInt32 v = 0; const char *t = getenv("CLASSICUS_ROSETTA"); Gestalt(gestaltSystemVersion, &v);
    return v >= 0x1060 && access(t ? t : "/usr/libexec/oah/translate", F_OK);
}
#else
/* asroot.py with a script and its arguments, as root: Mac OS X asks for an administrator's name and password */
FILE *AsRoot(NSArray *a, OSStatus *err)
{
    NSString *tool = @"/usr/bin/python"; AuthorizationRef au; FILE *f = NULL; const char *v[16]; unsigned i;
    a = [[NSArray arrayWithObject:BIN(@"asroot.py")] arrayByAddingObjectsFromArray:a]; *err = noErr;
    if (getenv("CLASSICUS_SETUP_SUDO")) {     /* for testing: administrator without a password dialog */
        NSPipe *p = [NSPipe pipe]; NSTask *t = [[NSTask alloc] init]; [t setLaunchPath:@"/usr/bin/sudo"]; [t setArguments:[[NSArray arrayWithObject:tool] arrayByAddingObjectsFromArray:a]];
        [t setStandardOutput:p]; [t setStandardInput:[NSFileHandle fileHandleWithNullDevice]]; [t launch]; return fdopen(dup([[p fileHandleForReading] fileDescriptor]), "r");
    }
    for (i = 0; i < [a count] && i < 15; i++) v[i] = [[a objectAtIndex:i] fileSystemRepresentation]; v[i] = NULL;
    *err = AuthorizationCreate(NULL, kAuthorizationEmptyEnvironment, kAuthorizationFlagDefaults, &au); if (*err) return NULL;
    *err = AuthorizationExecuteWithPrivileges(au, [tool fileSystemRepresentation], kAuthorizationFlagDefaults, (char * const *)v, &f);
    AuthorizationFree(au, kAuthorizationFlagDefaults);
    if (!*err && !f) *err = -1;
    return *err ? NULL : f;
}
#endif
#include "Folders.m"
NSString *ClassicLacksLanguage(void)
{
#ifdef CLASSICUS_INTEL
    return MissingLanguage([Support() stringByAppendingPathComponent:@"Classic Startup.app"]);
#else
    return MissingLanguage(@"/System/Library/CoreServices/Classic Startup.app");
#endif
}
static NSString *Run(NSString *tool, NSArray *args)     /* output of a short command */
{
    NSTask *t = [[[NSTask alloc] init] autorelease]; NSPipe *p = [NSPipe pipe]; NSData *d;
    if (![[NSFileManager defaultManager] isExecutableFileAtPath:tool]) return @"";
    [t setLaunchPath:tool]; [t setArguments:args]; [t setStandardOutput:p]; [t setStandardError:[NSFileHandle fileHandleWithNullDevice]]; [t setStandardInput:[NSFileHandle fileHandleWithNullDevice]];
    [t launch]; d = [[p fileHandleForReading] readDataToEndOfFile]; [t waitUntilExit];
    return [[[NSString alloc] initWithData:d encoding:NSUTF8StringEncoding] autorelease];
}

#ifdef CLASSICUS_INTEL
void MountMacOS9(void)      /* the disk image that Setup makes for Mac OS 9 ("Mac OS 9.sparseimage", or with a number if there was one already) */
{
    NSString *c = ChosenSystemFolder(), *n; NSEnumerator *e; NSArray *a; NSMutableArray *m = [NSMutableArray array]; BOOL there = c && SystemFile(c);
    a = [[[NSFileManager defaultManager] directoryContentsAtPath:Support()] sortedArrayUsingSelector:@selector(compare:)];
    for (e = [a objectEnumerator]; (n = [e nextObject]); ) if ([n hasPrefix:@"Mac OS 9"] && [[n pathExtension] isEqualToString:@"sparseimage"]) [m addObject:n];
    /* several, for several languages perhaps: all of them, so that the Classic pane shows all to choose from */
    if (there && ([m count] < 2 || ![c hasPrefix:@"/Volumes/"])) return;
    for (e = [m objectEnumerator]; (n = [e nextObject]); ) {
        if (![[NSFileManager defaultManager] fileExistsAtPath:[@"/Volumes" stringByAppendingPathComponent:[n stringByDeletingPathExtension]]])
            Run(@"/usr/bin/hdiutil", [NSArray arrayWithObjects:@"attach", @"-noverify", [Support() stringByAppendingPathComponent:n], nil]);
    }
}
#endif
/* ---- views ---- */
@interface SetupBackground : NSView { @public int page; NSImage *icon; } @end
@implementation SetupBackground
- (BOOL)isFlipped { return YES; }
- (void)drawRect:(NSRect)r
{
    NSRect b = [self bounds], s = b; int i; id g;
    [[NSColor whiteColor] set]; NSRectFill(b);
    s.size.width = 196; [[NSColor colorWithCalibratedRed:.839 green:.866 blue:.898 alpha:1] set]; NSRectFill(s);
    [[NSColor colorWithCalibratedWhite:.65 alpha:1] set]; NSRectFill(NSMakeRect(196, 0, 1, b.size.height));
    [[NSColor colorWithCalibratedWhite:.85 alpha:1] set]; NSRectFill(NSMakeRect(197, b.size.height - 57, b.size.width, 1));
    [icon setFlipped:YES]; [icon drawInRect:NSMakeRect(18, 22, 64, 64) fromRect:NSZeroRect operation:NSCompositeSourceOver fraction:1];
    [@"Classicus Setup" drawAtPoint:NSMakePoint(20, 96) withAttributes:[NSDictionary dictionaryWithObjectsAndKeys:[NSFont boldSystemFontOfSize:14], NSFontAttributeName, nil]];
    for (i = 0; i < NPAGES; i++) {
        NSRect row = NSMakeRect(0, 132 + i * 28, 196, 24), c = NSMakeRect(20, 136 + i * 28, 16, 16); BOOL cur = i == page; NSColor *tc; NSString *n;
        if (cur) { [[NSColor colorWithCalibratedRed:.23 green:.46 blue:.77 alpha:1] set]; NSRectFill(row); g = [[(id)[NSClassFromString(@"NSGradient") alloc] initWithStartingColor:[NSColor colorWithCalibratedRed:.36 green:.58 blue:.84 alpha:1] endingColor:[NSColor colorWithCalibratedRed:.10 green:.34 blue:.70 alpha:1]] autorelease]; [g drawInRect:row angle:90]; }
        tc = cur ? [NSColor whiteColor] : i < page ? [NSColor blackColor] : [NSColor colorWithCalibratedWhite:.45 alpha:1];
        [(i < page ? [NSColor colorWithCalibratedRed:.25 green:.62 blue:.22 alpha:1] : cur ? [NSColor whiteColor] : [NSColor colorWithCalibratedWhite:.55 alpha:1]) set];
        [[NSBezierPath bezierPathWithOvalInRect:c] fill];
        if (i < page) {
            NSBezierPath *p = [NSBezierPath bezierPath]; [p moveToPoint:NSMakePoint(c.origin.x + 4, c.origin.y + 8.5)]; [p lineToPoint:NSMakePoint(c.origin.x + 7, c.origin.y + 11.5)]; [p lineToPoint:NSMakePoint(c.origin.x + 12, c.origin.y + 4.5)];
            [p setLineWidth:2]; [[NSColor whiteColor] set]; [p stroke];
        } else {
            NSDictionary *a = [NSDictionary dictionaryWithObjectsAndKeys:[NSFont boldSystemFontOfSize:10], NSFontAttributeName, cur ? [NSColor colorWithCalibratedRed:.10 green:.34 blue:.70 alpha:1] : [NSColor whiteColor], NSForegroundColorAttributeName, nil];
            n = [NSString stringWithFormat:@"%d", i + 1]; [n drawAtPoint:NSMakePoint(c.origin.x + 8 - [n sizeWithAttributes:a].width / 2, c.origin.y + 1.5) withAttributes:a];
        }
        [kNames[i] drawAtPoint:NSMakePoint(46, 135 + i * 28) withAttributes:[NSDictionary dictionaryWithObjectsAndKeys:cur ? [NSFont boldSystemFontOfSize:12] : [NSFont systemFontOfSize:12], NSFontAttributeName, tc, NSForegroundColorAttributeName, nil]];
    }
}
@end

/* a grey card with an icon, a title and a text; as a drop zone it has a dashed border and takes files */
@interface SetupCard : NSView { @public NSImage *image; NSString *title, *text; BOOL zone, hot; int state, narrow; id target; } @end   /* state: 0, 1 ok, -1 wrong */
@implementation SetupCard
- (BOOL)isFlipped { return YES; }
- (void)dealloc { [image release]; [title release]; [text release]; [super dealloc]; }
- (void)setImage:(NSImage *)i title:(NSString *)t text:(NSString *)x state:(int)s
{ if (i != image) { [image release]; image = [i retain]; } if (t != title) { [title release]; title = [t copy]; } if (x != text) { [text release]; text = [x copy]; } state = s; [self setNeedsDisplay:YES]; }
- (void)drawRect:(NSRect)r
{
    NSRect b = NSInsetRect([self bounds], 1.5, 1.5); NSBezierPath *p = [NSBezierPath bezierPathWithRoundedRect:b xRadius:7 yRadius:7]; float iw = zone ? 48 : 32, x = 14 + iw + 12, y; NSRect tr; NSMutableParagraphStyle *ps = [[[NSMutableParagraphStyle alloc] init] autorelease];
    NSDictionary *a1, *a2; NSSize s1, s2;
    [[NSColor colorWithCalibratedWhite:hot ? .88 : .955 alpha:1] set]; [p fill];
    if (zone) { CGFloat d[2] = { 6, 4 }; [p setLineDash:d count:2 phase:0]; [p setLineWidth:hot ? 2 : 1.5];
        [(state > 0 ? [NSColor colorWithCalibratedRed:.25 green:.62 blue:.22 alpha:1] : state < 0 ? [NSColor colorWithCalibratedRed:.80 green:.20 blue:.15 alpha:1] : [NSColor colorWithCalibratedWhite:.6 alpha:1]) set]; [p stroke]; }
    [image setFlipped:YES]; [image drawInRect:NSMakeRect(14, (b.size.height + 3 - iw) / 2, iw, iw) fromRect:NSZeroRect operation:NSCompositeSourceOver fraction:1];
    [ps setLineBreakMode:NSLineBreakByWordWrapping];
    a1 = [NSDictionary dictionaryWithObjectsAndKeys:[NSFont boldSystemFontOfSize:12], NSFontAttributeName, ps, NSParagraphStyleAttributeName, nil];
    a2 = [NSDictionary dictionaryWithObjectsAndKeys:[NSFont systemFontOfSize:11], NSFontAttributeName, state < 0 ? [NSColor colorWithCalibratedRed:.65 green:.12 blue:.08 alpha:1] : [NSColor colorWithCalibratedWhite:.3 alpha:1], NSForegroundColorAttributeName, ps, NSParagraphStyleAttributeName, nil];
    tr = NSMakeRect(x, 0, b.size.width - x - 12 - narrow, 200); s2 = [text boundingRectWithSize:tr.size options:NSStringDrawingUsesLineFragmentOrigin attributes:a2].size;
    s1 = [title boundingRectWithSize:tr.size options:NSStringDrawingUsesLineFragmentOrigin attributes:a1].size; if (s1.height < 17) s1.height = 17;
    y = (b.size.height + 3 - s1.height - s2.height) / 2; tr.origin.y = y; tr.size.height = s1.height + 2; [title drawWithRect:tr options:NSStringDrawingUsesLineFragmentOrigin attributes:a1];
    tr.origin.y = y + s1.height; tr.size.height = s2.height + 2; [text drawWithRect:tr options:NSStringDrawingUsesLineFragmentOrigin attributes:a2];
}
- (NSDragOperation)draggingEntered:(id <NSDraggingInfo>)i { hot = YES; [self setNeedsDisplay:YES]; return NSDragOperationCopy; }
- (void)draggingExited:(id <NSDraggingInfo>)i { hot = NO; [self setNeedsDisplay:YES]; }
- (BOOL)prepareForDragOperation:(id <NSDraggingInfo>)i { hot = NO; [self setNeedsDisplay:YES]; return YES; }
- (BOOL)performDragOperation:(id <NSDraggingInfo>)i
{
    NSArray *f = [[i draggingPasteboard] propertyListForType:NSFilenamesPboardType];
    if ([f count]) [target performSelector:@selector(chooseAll:) withObject:f afterDelay:0.05];
    return [f count] > 0;
}
@end

@implementation SetupController
+ (SetupController *)shared { static SetupController *c; if (!c) c = [[SetupController alloc] init]; return c; }

static NSImage *FileIcon(NSString *p) { NSImage *i = [[[[NSWorkspace sharedWorkspace] iconForFile:p] copy] autorelease]; [i setSize:NSMakeSize(128, 128)]; return i; }
static NSImage *TypeIcon(NSString *t) { NSImage *i = [[[[NSWorkspace sharedWorkspace] iconForFileType:t] copy] autorelease]; [i setSize:NSMakeSize(128, 128)]; return i; }
static NSImage *NamedIcon(NSString *n)
{   /* Leopard's own icons */
    if ([n isEqualToString:@"DVD"]) { NSImage *d = [[[NSImage alloc] initWithContentsOfFile:@"/System/Library/Extensions/IODVDStorageFamily.kext/Contents/Resources/DVD.icns"] autorelease]; if (d) return d; n = @"CDAudioVolumeIcon"; }
    NSImage *i = [[[NSImage alloc] initWithContentsOfFile:[NSString stringWithFormat:@"/System/Library/CoreServices/CoreTypes.bundle/Contents/Resources/%@.icns", n]] autorelease];
    return i ? i : TypeIcon(@"dmg");
}

- (NSTextField *)label:(NSString *)s frame:(NSRect)r size:(float)sz bold:(BOOL)b color:(NSColor *)c
{
    NSTextField *f = [[[NSTextField alloc] initWithFrame:r] autorelease];
    [f setStringValue:s]; [f setEditable:NO]; [f setBordered:NO]; [f setDrawsBackground:NO]; [f setFont:b ? [NSFont boldSystemFontOfSize:sz] : [NSFont systemFontOfSize:sz]]; if (c) [f setTextColor:c];
    [page addSubview:f]; return f;
}
- (NSButton *)button:(NSString *)t action:(SEL)a x:(float)right y:(float)y in:(NSView *)v
{   /* right-aligned at x */
    NSButton *b = [[[NSButton alloc] initWithFrame:NSMakeRect(0, 0, 100, 32)] autorelease]; NSRect r;
    [b setTitle:t]; [b setBezelStyle:NSRoundedBezelStyle]; [b setFont:[NSFont systemFontOfSize:13]]; [b setTarget:self]; [b setAction:a]; [b sizeToFit]; r = [b frame];
    r.size.width += 12; if (r.size.width < 96) r.size.width = 96; r.size.height = 32; r.origin = NSMakePoint(right - r.size.width, y); [b setFrame:r]; [v addSubview:b]; return b;
}
- (SetupCard *)card:(NSRect)r image:(NSImage *)i title:(NSString *)t text:(NSString *)x zone:(BOOL)z
{
    SetupCard *c = [[[SetupCard alloc] initWithFrame:r] autorelease]; c->zone = z; c->target = self; [c setImage:i title:t text:x state:0];
    if (z) [c registerForDraggedTypes:[NSArray arrayWithObject:NSFilenamesPboardType]];
    [page addSubview:c]; return c;
}
#define GREY [NSColor colorWithCalibratedWhite:.35 alpha:1]
- (void)head:(NSString *)t text:(NSString *)x
{ [self label:t frame:NSMakeRect(24, 24, 500, 28) size:20 bold:YES color:nil]; [self label:x frame:NSMakeRect(24, 56, 496, 48) size:12 bold:NO color:GREY]; }

- (void)show
{
    if (!window) {
        window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 744, 486) styleMask:NSTitledWindowMask | NSClosableWindowMask | NSMiniaturizableWindowMask backing:NSBackingStoreBuffered defer:NO];
        [window setTitle:@"Classicus Setup"]; [window setReleasedWhenClosed:NO]; [window setDelegate:self]; [window center];
        back = [[SetupBackground alloc] initWithFrame:[[window contentView] frame]]; [window setContentView:back];
        back->icon = [[NSImage alloc] initWithContentsOfFile:[[NSBundle mainBundle] pathForResource:@"Classicus" ofType:@"icns"]];
        [[[NSWorkspace sharedWorkspace] notificationCenter] addObserver:self selector:@selector(mounted:) name:NSWorkspaceDidMountNotification object:nil];
        [[[NSWorkspace sharedWorkspace] notificationCenter] addObserver:self selector:@selector(unmounted:) name:NSWorkspaceDidUnmountNotification object:nil];
        images = [[NSMutableArray alloc] init]; found = [[NSMutableArray alloc] init]; queue = [[NSMutableArray alloc] init];
        /* to update Classicus there is nothing to choose */
        [self go:ClassicInstalled() && MacOS9Installed() && (Away() || Outdated()) && !ClassicLacksLanguage()
#ifdef CLASSICUS_INTEL
            && !LacksRosetta()
#endif
            ? INSTALL : WELCOME];
    }
    { ProcessSerialNumber me = { 0, kCurrentProcess }; TransformProcessType(&me, kProcessTransformToForegroundApplication); SetFrontProcess(&me); }   /* Dock icon and menu bar while Setup is open */
    [NSApp activateIgnoringOtherApps:YES]; [window makeKeyAndOrderFront:nil];
}
- (BOOL)isOpen { return [window isVisible]; }

- (void)go:(int)n
{
    NSString *fwd = n == WELCOME ? @"Get Started" : n == INSTALL ? @"Install" : n == DONE ? @"Start Classic" : @"Continue";
    back->page = cur = n; [page removeFromSuperview]; [nextButton removeFromSuperview]; [backButton removeFromSuperview]; zone = nil; bar = nil; phase = nil; popup = nil;
    page = [[[SetupPage alloc] initWithFrame:NSMakeRect(197, 0, 547, 429)] autorelease]; [back addSubview:page];
    nextButton = [self button:fwd action:@selector(next:) x:730 y:440 in:back]; [nextButton setKeyEquivalent:@"\r"];
    backButton = [self button:n == DONE ? @"Close" : @"Go Back" action:@selector(previous:) x:[nextButton frame].origin.x y:440 in:back];
    if (n == WELCOME) {
        [backButton setHidden:YES];
#ifdef CLASSICUS_INTEL
        if (ClassicInstalled()) { [backButton removeFromSuperview]; backButton = [self button:@"Remove Classicus\u2026" action:@selector(removeAll:) x:[nextButton frame].origin.x y:440 in:back]; [backButton setTarget:[NSApp delegate]]; }
#endif
    }
    if (n == WELCOME) [self pageWelcome]; else if (n == TIGER) [self pageTiger]; else if (n == MACOS9) [self pageMacOS9]; else if (n == INSTALL) [self pageInstall]; else [self pageDone];
    [back setNeedsDisplay:YES];
}
- (void)next:(id)s
{
    if (cur == INSTALL) { [self install]; return; }
    if (cur == DONE) { [self finish:YES]; return; }
    [self go:cur + 1];
}
- (void)previous:(id)s { if (cur == DONE) [self finish:NO]; else if (cur > 0 && !busy) [self go:cur - 1]; }

#ifdef CLASSICUS_INTEL
/* "Install Rosetta" is a PowerPC program: to open it, Mac OS X has to install Rosetta, and asks */
- (void)getRosetta:(id)s { if (LacksRosetta()) [NSTask launchedTaskWithLaunchPath:@"/usr/bin/open" arguments:[NSArray arrayWithObject:BIN(@"Install Rosetta.app")]]; }
- (void)rosettaCheck:(NSTimer *)t
{
    if (cur != WELCOME) { [t invalidate]; return; }
    if (LacksRosetta()) return;
    [t invalidate]; [self go:WELCOME]; [NSApp activateIgnoringOtherApps:YES]; [window makeKeyAndOrderFront:nil];
}
#endif
- (void)pageWelcome
{
    [self head:@"Welcome to Classicus!" text:@"Classicus brings the Classic Environment back to Mac OS X Leopard on PowerPC Macs and Intel Macs running Mac OS X Tiger through Mac OS X Snow Leopard. Setup will need two additional components from you:"];
    [self card:NSMakeRect(24, 112, 498, 108) image:NamedIcon(@"DVD") title:@"Mac OS X 10.4 Tiger (PowerPC) for Extracting the Classic Environment Components" text:@"The Mac OS X 10.4 Tiger (PowerPC) installation DVD or CDs, either physical copies or disc images of them (.iso, .cdr, .dmg, or .toast), another partition or disk with Mac OS X Tiger installed onto it, or an export of the needed component files from another Mac running Mac OS X 10.4 Tiger (PowerPC)." zone:NO];
    [self card:NSMakeRect(24, 227, 498, 66) image:NamedIcon(@"GenericFolderIcon") title:@"A Mac OS 9 System Folder" text:@"If this Mac contains one already, Setup will attempt to automatically find it. If not, Setup can install it from a Mac OS 9 package, or you can skip this step for now." zone:NO];
#ifdef CLASSICUS_INTEL
    if (LacksRosetta()) {
        SetupCard *c = [self card:NSMakeRect(24, 300, 498, 66) image:NamedIcon(@"AlertCautionIcon") title:@"Rosetta isn't installed yet" text:@"" zone:NO]; NSButton *b;
        [c setImage:NamedIcon(@"AlertCautionIcon") title:@"Rosetta is needed first" text:@"Classic needs it on Mac OS X Snow Leopard. Click Install in the message of Mac OS X, which gets it from Apple." state:0]; c->narrow = 140;
        b = [self button:@"Install Rosetta\u2026" action:@selector(getRosetta:) x:516 y:317 in:page]; (void)b;
        [nextButton setEnabled:NO]; [NSTimer scheduledTimerWithTimeInterval:1 target:self selector:@selector(rosettaCheck:) userInfo:nil repeats:YES];
        if (!askedRosetta) { askedRosetta = YES; [self performSelector:@selector(getRosetta:) withObject:nil afterDelay:1.5]; }      /* by itself, once */
    } else
    [self card:NSMakeRect(24, 300, 498, 66) image:NamedIcon(@"HomeFolderIcon") title:@"No administrator password" text:@"Everything gets installed into the Library folder of your home folder. Mac OS X itself will not be modified, and Classicus can be completely removed from your computer again if desired." zone:NO];
#else
    [self card:NSMakeRect(24, 300, 498, 66) image:NamedIcon(@"LockedIcon") title:@"An administrator password" text:@"Classic is a part of the system. Classicus can be removed completely while leaving your files and Mac OS 9 alone." zone:NO];
#endif
    [self label:@"Classicus itself contains no Apple software or source code. This takes a few minutes." frame:NSMakeRect(24, 376, 496, 18) size:11 bold:NO color:GREY];
}

/* ---- Tiger ---- */
static NSString *Version(NSString *k) { NSRange r = [k rangeOfString:@" "]; return r.length ? [k substringFromIndex:r.location + 1] : @""; }
static BOOL Disc1(NSString *k) { return [k hasPrefix:@"disc1"]; }     /* of the CDs: Classic's other languages are on another disc */
/* the language of Mac OS 9 on this Mac, if Classic will have no files for it with what has been chosen */
- (NSString *)lacks
{
    NSString *l;
    if (langPath) return nil;
    if (!tigerPath) return ClassicInstalled() ? ClassicLacksLanguage() : nil;
    if (!Disc1(tigerKind) && ![tigerKind hasPrefix:@"disk"]) return nil;
    if (ClassicInstalled() && !ClassicLacksLanguage()) return nil;     /* the installed ones stay */
    l = MissingLanguage([tigerKind hasPrefix:@"disk"] ? [tigerPath stringByAppendingPathComponent:@"System/Library/CoreServices/Classic Startup.app"] : @"/nowhere");
    return [l isEqualToString:@"English"] ? nil : l;
}
- (void)tigerState
{
    NSString *l = [self lacks]; unsigned i;
    if (tigerPath) {
        NSString *v = Version(tigerKind), *n = tigerName ? tigerName : [tigerPath lastPathComponent], *t;
        if (Disc1(tigerKind)) t = langPath ? @"Both Disc 1 and Disc 2 of the Mac OS X Tiger installation CDs are needed for multi-language support in Classic Environment."
            : l ? [NSString stringWithFormat:@"Disc 1 of the Mac OS X Tiger installation CDs only contains Classic Environment in English, and Mac OS 9 on this Mac is in %@. Please drop installation Disc 2 here as well for supporting other languages.", l]
            : @"Disc 1 of the Mac OS X Tiger installation CDs, for Classic in English. Disc 2 is also needed if your copy of Mac OS 9 is in another language.";
        else t = [tigerKind hasPrefix:@"disc"] ? [NSString stringWithFormat:@"Mac OS X %@ installation disc. Classic has been detected on it.", v]
            : [tigerKind hasPrefix:@"disk"] ? (l ? [NSString stringWithFormat:@"A disk with Mac OS X %@. Classic has been detected on it, but not its additional language files. Mac OS 9 on this Mac will also need them. Use a Mac OS X Tiger installation DVD, or alternatively drop Disc 2 of the Mac OS X Tiger installation CDs.", v]
                : [NSString stringWithFormat:@"A disk with Mac OS X %@. Classic has been detected on it.", v]) : @"An export from a Mac with Mac OS X Tiger.";
        if (langPath && !Disc1(tigerKind)) t = [t stringByAppendingString:@" Classic Environment in languages other than English is extracted from Disc 2 of the Mac OS X Tiger installation CDs."];
        [zone setImage:FileIcon(tigerIcon ? tigerIcon : tigerPath) title:n text:t state:1];
    } else if (langPath && ClassicInstalled()) [zone setImage:FileIcon(langPath) title:langName text:@"Disc 2 of the Mac OS X Tiger installation CDs. Setup will use it to add languages other than English to Classic." state:1];
    else if (langPath) [zone setImage:FileIcon(langPath) title:@"Drop Disc 1 here" text:@"This is Disc 2 of the Mac OS X Tiger installation CDs with Classic's language support for non-English languages. Setup will use it. The backend of Classic Environment itself is on installation Disc 1." state:0];
    else if (l) [zone setImage:NamedIcon(@"DVD") title:[NSString stringWithFormat:@"Drop a Mac OS X Tiger installation DVD or Disc 2 of the CDs, for supporting %@.", l]
            text:[NSString stringWithFormat:@"Mac OS 9 on this Mac is in %@ and Classic will need the corresponding files for it. They are on the Mac OS X Tiger installation DVD and on installation Disc 2 of the CDs. The discs can be in any language.", l] state:0];
    else if (ClassicInstalled()) [zone setImage:NamedIcon(@"GenericApplicationIcon") title:@"The Classic environment is already installed" text:@"Just continue. To install it again, drop a Mac OS X Tiger installation disc here." state:1];
    else [zone setImage:NamedIcon(@"DVD") title:@"Drop the Mac OS X Tiger installation disc or disc image here." text:@"The DVD or CDs, disc images of them (.iso, .cdr, .dmg, .toast), a disk with Tiger, or \u201cClassicus Tiger Export.cpgz\u201d" state:0];
    [nextButton setEnabled:tigerPath != nil || ClassicInstalled()];
    /* what is on the disks of this Mac */
    [popup removeFromSuperview]; popup = nil;     /* never released, see os9State */
    if ([found count] > (ClassicInstalled() ? 0 : 1)) {
        popup = [[NSPopUpButton alloc] initWithFrame:NSMakeRect(22, 207, 390, 26) pullsDown:NO]; [popup setFont:[NSFont systemFontOfSize:12]];
        if (ClassicInstalled()) { [[popup menu] addItemWithTitle:@"Keep the Classic that is installed" action:NULL keyEquivalent:@""]; }
        for (i = 0; i < [found count]; i++) { NSArray *f = [found objectAtIndex:i]; NSString *k = [f objectAtIndex:1];
            [[popup menu] addItemWithTitle:[NSString stringWithFormat:[k hasPrefix:@"disk"] ? @"%@: Mac OS X %@" : @"%@: Mac OS X %@ install disc", [[f objectAtIndex:0] lastPathComponent], Version(k)] action:NULL keyEquivalent:@""];
            [[popup lastItem] setRepresentedObject:f]; if ([[f objectAtIndex:0] isEqualToString:tigerPath]) [popup selectItem:[popup lastItem]]; }
        if (tigerPath && ![[[popup selectedItem] representedObject] containsObject:tigerPath]) {      /* an export */
            [[popup menu] addItemWithTitle:[tigerPath lastPathComponent] action:NULL keyEquivalent:@""]; [[popup lastItem] setRepresentedObject:[NSArray arrayWithObjects:tigerPath, tigerKind, nil]]; [popup selectItem:[popup lastItem]]; }
        [popup setTarget:self]; [popup setAction:@selector(pickTiger:)]; [page addSubview:popup];
    }
}
- (void)pickTiger:(id)s
{
    NSArray *f = [[popup selectedItem] representedObject];
    if (f) { if (![[f objectAtIndex:0] isEqualToString:tigerPath]) { [tigerPath release]; tigerPath = [[f objectAtIndex:0] copy]; [tigerKind release]; tigerKind = [[f objectAtIndex:1] copy]; [tigerName release]; tigerName = nil; [tigerIcon release]; tigerIcon = nil; } }
    else { [tigerPath release]; tigerPath = nil; }
    [self performSelector:@selector(tigerState) withObject:nil afterDelay:0];
}
- (void)found:(NSString *)p kind:(NSString *)k
{
    unsigned i; for (i = 0; i < [found count]; i++) if ([[[found objectAtIndex:i] objectAtIndex:0] isEqualToString:p]) return;
    if ([k hasPrefix:@"disc"] || [k hasPrefix:@"disk"]) [found addObject:[NSArray arrayWithObjects:p, k, nil]];
}
- (void)takeLanguages:(NSString *)p name:(NSString *)n
{
    [langPath release]; langPath = [p copy]; [langName release]; langName = [(n ? n : [p lastPathComponent]) copy];
    if (cur == TIGER) [self tigerState];
}
/* a disc was taken out: with one CD drive, Disc 2 comes after Disc 1 */
- (void)unmounted:(NSNotification *)n
{
    NSFileManager *m = [NSFileManager defaultManager]; int i; if (busy) return;
    for (i = (int)[found count] - 1; i >= 0; i--) if (![m fileExistsAtPath:[[[found objectAtIndex:i] objectAtIndex:0] stringByAppendingPathComponent:@"System/Library"]]) [found removeObjectAtIndex:i];
    if (tigerPath && ![m fileExistsAtPath:tigerPath]) { [tigerPath release]; tigerPath = nil; }
    if (langPath && ![m fileExistsAtPath:langPath]) { [langPath release]; langPath = nil; }
    if (cur == TIGER) [self tigerState];
}
- (void)pageTiger
{
    [self head:@"Mac OS X 10.4 Tiger" text:@"Classic comes from Mac OS X Tiger. Any version of Mac OS X Tiger for PowerPC Macs will do (10.4 through 10.4.11). Intel versions of Mac OS X Tiger will not contain these files."];
    zone = [self card:NSMakeRect(24, 108, 498, 92) image:nil title:@"" text:@"" zone:YES]; popup = nil;
    [self button:@"Choose\u2026" action:@selector(browse:) x:526 y:204 in:page];
    [self label:@"Have a Mac that runs Tiger?" frame:NSMakeRect(24, 258, 496, 18) size:12 bold:YES color:nil];
    [self label:@"Copy the Tiger Export Kit to it and double-click \u201cExport from Tiger.command\u201d there. Then drop the \u201cClassicus Tiger Export.cpgz\u201d it makes here instead of a disc." frame:NSMakeRect(24, 278, 496, 48) size:11 bold:NO color:GREY];
    [self button:@"Show Tiger Export Kit" action:@selector(showKit:) x:526 y:324 in:page];
    [self tigerState];
    [self performSelector:@selector(scan) withObject:nil afterDelay:0.1];
}
- (void)showKit:(id)s { [[NSWorkspace sharedWorkspace] selectFile:KIT inFileViewerRootedAtPath:@""]; }
static NSString *CheckTiger(NSString *p) { NSString *k = Run(@"/bin/sh", [NSArray arrayWithObjects:BIN(@"classicus-tiger"), @"check", p, nil]); return [k stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]]; }

/* ---- Mac OS 9 ----
   What a dropped item is good for: "use" a System Folder that stays where it is; "folder" one on a read-only disk, to copy; "pkg" an
   installer package and "arc" an archive with one, "arcf" with a System Folder (see classicus-os9); "cd" a Mac OS 9 install CD, whose own System Folder is only for starting
   up from the CD; "old" a System Folder before 9.1; "sit" an archive that has to be unpacked first */
static NSString *CheckFolders(NSString *p)      /* the quick part, which uses the Resource Manager: for the main thread. "look" if the other one has to say; "cd:" if that finds nothing */
{
    NSFileManager *fm = [NSFileManager defaultManager]; NSMutableArray *a = [NSMutableArray array]; NSString *f; BOOL dir = NO;
    if (![fm fileExistsAtPath:p isDirectory:&dir]) return nil;
    if (dir) FindSystemFolders(p, 2, a);
    if ([a count]) {
        int v = SystemVersion(f = [a objectAtIndex:0]);
        if (v && v < 0x0910) return [@"old:" stringByAppendingString:VersionText(v)];
        if (Writable(f)) return [@"use:" stringByAppendingString:f];
        if (![fm fileExistsAtPath:[p stringByAppendingPathComponent:@"Mac OS Install"]] && ![fm fileExistsAtPath:[p stringByAppendingPathComponent:@"Software Installers"]]) return [@"folder:" stringByAppendingString:f];
    }
    return [a count] ? @"cd:" : @"look";
}
static NSString *LookInside(NSString *p)      /* for packages and archives: seconds for a disc, a minute for a big archive */
{
    NSString *k = [Run(@"/usr/bin/python", [NSArray arrayWithObjects:BIN(@"classicus-os9"), @"look", p, nil]) stringByTrimmingCharactersInSet:[NSCharacterSet newlineCharacterSet]];
    return [k hasPrefix:@"pkg:"] || [k hasPrefix:@"arc"] || [k hasPrefix:@"sit:"] ? k : nil;
}
/* what a package calls itself, "Mac OS 9 (Deutsch)" on Apple's disc with 16 of them */
static NSString *PackageName(NSString *p)
{
    NSString *n = [[NSDictionary dictionaryWithContentsOfFile:[p stringByAppendingPathComponent:@"Contents/Info.plist"]] objectForKey:@"CFBundleGetInfoString"];
    return [n isKindOfClass:[NSString class]] && [n hasPrefix:@"Mac OS 9"] ? n : [p lastPathComponent];
}
/* of several, the one in the language of this user's Mac OS X, or else US English */
static NSString *BestPackage(NSArray *a)
{
    static const struct { NSString *lang, *name; } l[] = { { @"en", @"US English" }, { @"de", @"Deutsch" }, { @"fr", @"Fran\u00e7ais" }, { @"ja", @"\u65e5\u672c\u8a9e" }, { @"es", @"Espa\u00f1ol" }, { @"it", @"Italiano" }, { @"nl", @"Nederlands" },
        { @"sv", @"Svenska" }, { @"da", @"Dansk" }, { @"no", @"Norsk" }, { @"nb", @"Norsk" }, { @"nn", @"Norsk" }, { @"fi", @"Suomi" }, { @"pt", @"Portugu\u00eas" }, { @"ko", @"\ud55c\uae00" },
        { @"zh-Hant", @"\u7e41\u9ad4\u4e2d\u6587" }, { @"zh_TW", @"\u7e41\u9ad4\u4e2d\u6587" }, { @"zh-TW", @"\u7e41\u9ad4\u4e2d\u6587" }, { @"zh", @"\u7b80\u4f53\u4e2d\u6587" } };
    NSArray *langs = [[[NSUserDefaults standardUserDefaults] arrayForKey:@"AppleLanguages"] arrayByAddingObject:@"en"]; unsigned i, j, k;
    if (!langs) langs = [NSArray arrayWithObject:@"en"];
    for (i = 0; i < [langs count]; i++) for (j = 0; j < sizeof l / sizeof *l; j++) if ([[langs objectAtIndex:i] hasPrefix:l[j].lang]) {
        for (k = 0; k < [a count]; k++) if ([PackageName([a objectAtIndex:k]) rangeOfString:l[j].name].length) return [a objectAtIndex:k];
        break; }
    return [a objectAtIndex:0];
}
static NSString *Where(NSString *f) { return [NSString stringWithFormat:@"\u201c%@\u201d on the disk \u201c%@\u201d", [f lastPathComponent], Volume(f)]; }
- (NSString *)os9Place
{
#ifndef CLASSICUS_INTEL
    NSMutableArray *a = [NSMutableArray array]; FindSystemFolders(@"/", 1, a);
    if ([a count]) return OS9PLACE @", beside the System Folder that is there already";
#endif
    return OS9PLACE;
}
- (void)os9State
{
    NSArray *have = SystemFolders(); unsigned i; NSString *use;
    if (!os9Path && [have count]) { [os9Kind release]; os9Kind = @"use"; os9Path = [[have objectAtIndex:0] copy]; }
    use = os9Path && [os9Kind isEqualToString:@"use"] ? os9Path : nil;
    if (use) {
        [zone setImage:NamedIcon(@"SystemFolderIcon") title:[VersionText(SystemVersion(use)) stringByAppendingString:@" is already there"] text:[Where(use) stringByAppendingString:@". There is nothing to install, just continue."] state:1];
        if (![have containsObject:use]) have = [[NSArray arrayWithObject:use] arrayByAddingObjectsFromArray:have];
    } else if (os9Path && [os9Kind isEqualToString:@"pkg"] && [packages count] > 1) [zone setImage:FileIcon(os9Path) title:PackageName(os9Path) text:[NSString stringWithFormat:@"There are %d versions of Mac OS 9 here. Choose the language you want below. Setup installs it on %@.", (int)[packages count], [self os9Place]] state:1];
    else if (os9Path) [zone setImage:FileIcon(os9Path) title:PackageName(os9Path) text:[os9Kind isEqualToString:@"folder"] ? [NSString stringWithFormat:@"%@, %@. Setup copies it to %@.", VersionText(SystemVersion(os9Path)), Where(os9Path), [self os9Place]] : [NSString stringWithFormat:@"This has Mac OS 9 in it. Setup installs it on %@.", [self os9Place]] state:1];
    else [zone setImage:NamedIcon(@"GenericFolderIcon") title:@"Drop Mac OS 9 here" text:@"A Mac OS 9 installer package, also zipped or on a disc image, or a disk or folder with a System Folder" state:0];
    [popup removeFromSuperview]; popup = nil;     /* never released: 10.4 still sends it a message after its action, and would crash */
    if (use && [have count] > 1) {      /* several: choose one */
        popup = [[NSPopUpButton alloc] initWithFrame:NSMakeRect(22, 207, 390, 26) pullsDown:NO]; [popup setFont:[NSFont systemFontOfSize:12]];
        for (i = 0; i < [have count]; i++) { NSString *f = [have objectAtIndex:i];
            [[popup menu] addItemWithTitle:FolderTitle(f) action:NULL keyEquivalent:@""]; [[popup lastItem] setRepresentedObject:f]; if ([f isEqualToString:use]) [popup selectItem:[popup lastItem]]; }
        [popup setTarget:self]; [popup setAction:@selector(pickFolder:)]; [page addSubview:popup];
    } else if (os9Path && !use && [os9Kind isEqualToString:@"pkg"] && [packages count] > 1) {
        popup = [[NSPopUpButton alloc] initWithFrame:NSMakeRect(22, 207, 390, 26) pullsDown:NO]; [popup setFont:[NSFont systemFontOfSize:12]];
        for (i = 0; i < [packages count]; i++) { NSString *f = [packages objectAtIndex:i];
            [[popup menu] addItemWithTitle:PackageName(f) action:NULL keyEquivalent:@""]; [[popup lastItem] setRepresentedObject:f]; if ([f isEqualToString:os9Path]) [popup selectItem:[popup lastItem]]; }
        [popup setTarget:self]; [popup setAction:@selector(pickFolder:)]; [page addSubview:popup];
    }
    [self os9Button];
}
- (void)os9Button
{
    NSRect r = [nextButton frame]; float right = NSMaxX(r);
    [nextButton setEnabled:YES]; [nextButton setTitle:os9Path ? @"Continue" : @"Skip"];
    [nextButton sizeToFit]; r = [nextButton frame]; r.size.width = r.size.width + 12 < 96 ? 96 : r.size.width + 12; r.size.height = 32; r.origin = NSMakePoint(right - r.size.width, 440); [nextButton setFrame:r];
    r.origin.x -= [backButton frame].size.width; r.size = [backButton frame].size; [backButton setFrame:r]; [back setNeedsDisplay:YES];
}
- (void)pickFolder:(id)s { NSString *f = [[popup selectedItem] representedObject]; [os9Path release]; os9Path = [f copy]; [self performSelector:@selector(os9State) withObject:nil afterDelay:0]; }
- (void)pageMacOS9
{
    [self head:@"Mac OS 9, If You Need It" text:@"Classic starts Mac OS 9 (9.1 or later) from a System Folder on any disk. If you have one, there is nothing to do here. You can also skip this step."];
    zone = [self card:NSMakeRect(24, 108, 498, 92) image:nil title:@"" text:@"" zone:YES]; popup = nil;
    [self button:@"Choose\u2026" action:@selector(browse:) x:526 y:204 in:page];
    [self label:@"Don't have Mac OS 9?" frame:NSMakeRect(24, 250, 496, 18) size:12 bold:YES color:nil];
    [self label:@"It is on the Mac OS 9 or software restore discs of older Macs. The Internet Archive and the Macintosh Repository, websites that aren't connected with Classicus or Apple, keep installers in several languages. Mac OS 9 is still Apple's software: use a copy you have a licence for." frame:NSMakeRect(24, 270, 496, 60) size:11 bold:NO color:GREY];
    [self label:@"If Safari can't open the page, download the file on another computer and copy it here." frame:NSMakeRect(24, 334, 496, 18) size:11 bold:NO color:GREY];
    sites = [[[NSPopUpButton alloc] initWithFrame:NSMakeRect(22, 356, 250, 26) pullsDown:NO] autorelease]; [sites setFont:[NSFont systemFontOfSize:12]]; [sites addItemWithTitle:kSites[0][0]]; [sites addItemWithTitle:kSites[1][0]]; [page addSubview:sites];
    [self button:@"Open Web Page" action:@selector(openWeb:) x:526 y:356 in:page]; [self button:@"Copy Address" action:@selector(copyWeb:) x:396 y:356 in:page];
    if (os9Path && [os9Kind isEqualToString:@"use"] && !SystemFile(os9Path)) { [os9Path release]; os9Path = nil; }     /* its disk has gone */
    [self os9State];
    if (!os9Path) [self performSelector:@selector(scan) withObject:nil afterDelay:0.1];
}
- (void)openWeb:(id)s { [[NSWorkspace sharedWorkspace] openURL:[NSURL URLWithString:kSites[[sites indexOfSelectedItem]][1]]]; }
- (void)copyWeb:(id)s { NSPasteboard *p = [NSPasteboard generalPasteboard]; [p declareTypes:[NSArray arrayWithObject:NSStringPboardType] owner:nil]; [p setString:kSites[[sites indexOfSelectedItem]][1] forType:NSStringPboardType]; }

/* ---- choosing ---- */
- (void)browse:(id)s
{
    NSOpenPanel *o = [NSOpenPanel openPanel]; [o setCanChooseDirectories:YES]; [o setCanChooseFiles:YES]; [o setPrompt:@"Choose"];
    [o setAllowsMultipleSelection:cur == TIGER];
    [o setMessage:cur == TIGER ? @"Choose the Mac OS X Tiger disc or its image (or both Disc 1 and Disc 2 of the CDs), a disk with Tiger, or a Tiger export." : @"Choose a Mac OS 9 installer package, an archive or disc image with one, or a disk or folder with a System Folder."];
    [o beginSheetForDirectory:nil file:nil types:nil modalForWindow:window modalDelegate:self didEndSelector:@selector(browsed:code:info:) contextInfo:NULL];
}
- (void)browsed:(NSOpenPanel *)o code:(int)c info:(void *)i { if (c == NSOKButton) { [o orderOut:nil]; [self chooseAll:[o filenames]]; } }
- (void)scan      /* a disc that is in already, or a partition */
{
    NSEnumerator *e; NSString *v; int at = cur;
    if (busy || (cur != TIGER && cur != MACOS9) || (cur == MACOS9 && os9Path)) return;
    NSMutableArray *rest = [NSMutableArray array];
    for (e = [[[NSWorkspace sharedWorkspace] mountedLocalVolumePaths] objectEnumerator]; (v = [e nextObject]) && cur == at; ) {
        if ([v isEqualToString:@"/"]) continue;
        if (cur == TIGER) { NSString *k = CheckTiger(v); [self found:v kind:k];
            if ([k isEqualToString:@"langs"] && !langPath && (!ClassicInstalled() || ClassicLacksLanguage())) [self takeLanguages:v name:nil]; }
        else { NSString *k = CheckFolders(v); if ([self good:k]) { [self takeMacOS9:k]; return; } if ([k isEqualToString:@"look"] || [k isEqualToString:@"cd:"]) [rest addObject:v]; }
    }
    if (at == MACOS9 && [rest count] && !scanning) { scanning = YES; [NSThread detachNewThreadSelector:@selector(scanInside:) toTarget:self withObject:rest]; }
    if (cur != TIGER || at != TIGER) return;
    if (!tigerPath && [found count]) {      /* chosen by itself: a disc rather than a disk, and only if Classic needs it */
        unsigned i, b = 0; int n, best = -1; NSString *k;
        for (i = 0; i < [found count]; i++) { k = [[found objectAtIndex:i] objectAtIndex:1]; n = Disc1(k) ? 1 : [k hasPrefix:@"disc"] ? 2 : 0; if (n > best) { best = n; b = i; } }
        if (!ClassicInstalled() || (best == 2 && !langPath && ClassicLacksLanguage())) { NSArray *f = [found objectAtIndex:b]; [self takeTiger:[f objectAtIndex:0] kind:[f objectAtIndex:1] name:nil icon:nil]; return; }
    }
    [self tigerState];
}
- (void)scanInside:(NSArray *)a     /* own thread */
{
    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init]; NSEnumerator *e = [a objectEnumerator]; NSString *v, *k = nil;
    while (![self good:k] && (v = [e nextObject])) k = LookInside(v);
    [self performSelectorOnMainThread:@selector(scannedInside:) withObject:[self good:k] ? k : @"" waitUntilDone:NO]; [pool release];
}
- (void)scannedInside:(NSString *)k { scanning = NO; if ([k length] && cur == MACOS9 && !busy && !os9Path) [self takeMacOS9:k]; }
- (void)mounted:(NSNotification *)n { if (!busy) [self performSelector:@selector(scan) withObject:nil afterDelay:1]; }
- (void)takeTiger:(NSString *)p kind:(NSString *)k name:(NSString *)n icon:(NSString *)i
{
    [tigerPath release]; tigerPath = [p copy]; [tigerKind release]; tigerKind = [k copy]; [tigerName release]; tigerName = [n copy]; [tigerIcon release]; tigerIcon = [i copy];
    [self found:p kind:k]; if (cur == TIGER) [self tigerState];
}
- (BOOL)good:(NSString *)k { return [k hasPrefix:@"use:"] || [k hasPrefix:@"folder:"] || [k hasPrefix:@"pkg:"] || [k hasPrefix:@"arc"]; }
- (void)takeMacOS9:(NSString *)k
{
    NSRange r = [k rangeOfString:@":"]; [os9Kind release]; os9Kind = [[k substringToIndex:r.location] copy]; [os9Path release]; os9Path = nil; [packages release]; packages = nil;
    if ([os9Kind isEqualToString:@"pkg"]) {      /* a line for each package */
        NSMutableArray *a = [NSMutableArray array]; NSEnumerator *e = [[k componentsSeparatedByString:@"\n"] objectEnumerator]; NSString *l;
        while ((l = [e nextObject])) if ([l hasPrefix:@"pkg:"]) [a addObject:[l substringFromIndex:4]];
        packages = [a copy]; os9Path = [BestPackage(a) copy];
    } else os9Path = [[k substringFromIndex:r.location + 1] copy];
    if (cur == MACOS9) [self os9State];
}
- (void)wrong:(NSString *)p text:(NSString *)t { if (cur == TIGER) { [tigerPath release]; tigerPath = nil; } else { [os9Path release]; os9Path = nil; }  [zone setImage:FileIcon(p) title:[p lastPathComponent] text:t state:-1]; }
/* several at once: Disc 1 and Disc 2 of the CDs, in any order */
- (void)chooseAll:(NSArray *)f { if (busy || ![f count]) return; [queue setArray:cur == TIGER ? f : [NSArray arrayWithObject:[f objectAtIndex:0]]]; [self nextInQueue]; }
- (void)nextInQueue { NSString *p; if (busy || ![queue count]) return; p = [[[queue objectAtIndex:0] retain] autorelease]; [queue removeObjectAtIndex:0]; [self choose:p]; }
- (void)choose:(NSString *)p
{
    NSString *e = [[p pathExtension] lowercaseString];
    if (busy) return;
    if ([[NSArray arrayWithObjects:@"iso", @"cdr", @"dmg", @"toast", @"img", @"dvdr", nil] containsObject:e]) {
        busy = YES; [nextButton setEnabled:NO]; [backButton setEnabled:NO];
        [zone setImage:FileIcon(p) title:[p lastPathComponent] text:@"Opening the disc image\u2026" state:0];
        [NSThread detachNewThreadSelector:@selector(attach:) toTarget:self withObject:p];
    } else { [zone setImage:FileIcon(p) title:[p lastPathComponent] text:@"Looking inside\u2026" state:0]; [zone display]; [self examine:p image:nil]; }
}
- (void)examineMacOS9:(NSString *)p shown:(NSString *)shown
{
    NSString *k = CheckFolders(p);
    if (![k isEqualToString:@"look"] && ![k isEqualToString:@"cd:"]) { [self os9:k shown:shown]; return; }
    busy = YES; [nextButton setEnabled:NO]; [backButton setEnabled:NO]; [popup setEnabled:NO];
    [zone setImage:FileIcon(shown) title:[shown lastPathComponent] text:@"Looking inside. This can take a minute\u2026" state:0];
    [NSThread detachNewThreadSelector:@selector(lookInside:) toTarget:self withObject:[NSArray arrayWithObjects:p, shown, k, nil]];
}
- (void)lookInside:(NSArray *)a     /* own thread */
{
    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init]; NSString *k = LookInside([a objectAtIndex:0]), *q = [a objectAtIndex:2];
    [self performSelectorOnMainThread:@selector(lookedInside:) withObject:[NSArray arrayWithObjects:[a objectAtIndex:1], k ? k : [q isEqualToString:@"cd:"] ? q : @"", nil] waitUntilDone:NO]; [pool release];
}
- (void)lookedInside:(NSArray *)a { busy = NO; [backButton setEnabled:YES]; [popup setEnabled:YES]; [self os9:[a objectAtIndex:1] shown:[a objectAtIndex:0]]; }
- (void)attach:(NSString *)p     /* own thread */
{
    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init]; NSString *mp = nil; int t;
    /* -noautofsck: when an image wasn't closed properly, hdiutil would ask whether to open it, where nobody can answer. It is only read. */
    for (t = 0; t < 2 && !mp; t++) {      /* a .toast without a header needs to be told that it is a raw image */
        NSMutableArray *a = [NSMutableArray arrayWithObjects:@"attach", @"-readonly", @"-nobrowse", @"-noautoopen", @"-noverify", @"-noautofsck", @"-plist", nil]; NSDictionary *d, *q; NSEnumerator *e; NSString *o;
        if (t) { [a addObject:@"-imagekey"]; [a addObject:@"diskimage-class=CRawDiskImage"]; }
        if (t && [[[NSFileManager defaultManager] fileAttributesAtPath:p traverseLink:YES] fileSize] < 10000000) break;     /* not a disc; hdiutil would wait forever */
        [a insertObject:@"/usr/bin/hdiutil" atIndex:0]; [a insertObject:@"180" atIndex:0]; [a insertObject:@"alarm shift; exec @ARGV" atIndex:0]; [a insertObject:@"-e" atIndex:0];
        [a addObject:p]; o = Run(@"/usr/bin/perl", a);
        d = [o length] ? [NSPropertyListSerialization propertyListFromData:[o dataUsingEncoding:NSUTF8StringEncoding] mutabilityOption:0 format:NULL errorDescription:NULL] : nil;
        if ([d isKindOfClass:[NSDictionary class]]) for (e = [[d objectForKey:@"system-entities"] objectEnumerator]; (q = [e nextObject]); ) if ([q objectForKey:@"mount-point"]) mp = [q objectForKey:@"mount-point"];
        if (!mp && [d isKindOfClass:[NSDictionary class]] && [[d objectForKey:@"system-entities"] count] && (o = [[[d objectForKey:@"system-entities"] objectAtIndex:0] objectForKey:@"dev-entry"]))
            Run(@"/usr/bin/hdiutil", [NSArray arrayWithObjects:@"detach", o, nil]);     /* attached, but nothing in it that Mac OS X can mount */
    }
    [self performSelectorOnMainThread:@selector(attached:) withObject:[NSArray arrayWithObjects:p, mp ? mp : @"", nil] waitUntilDone:NO];
    [pool release];
}
- (void)attached:(NSArray *)a
{
    NSString *p = [a objectAtIndex:0], *m = [a objectAtIndex:1];
    busy = NO; [backButton setEnabled:YES]; [nextButton setEnabled:YES];
    if (![m length]) { [self wrong:p text:@"This disc image can't be opened. If it opens in the Finder, open it there; Setup will find it by itself."]; [self keep]; [queue removeAllObjects]; return; }
    [images addObject:m]; [self examine:m image:p];
}
- (void)keep { if (cur == TIGER) [nextButton setEnabled:tigerPath != nil || ClassicInstalled()]; }
- (void)examine:(NSString *)p image:(NSString *)img
{
    NSString *shown = img ? img : p;
    if (cur == TIGER) {
        NSString *k = CheckTiger(p), *v = [k rangeOfString:@" "].length ? [k substringFromIndex:[k rangeOfString:@" "].location + 1] : @"";
        if ([k hasPrefix:@"disc"] || [k hasPrefix:@"disk"] || [k isEqualToString:@"export"]) { [self takeTiger:p kind:k name:img ? [img lastPathComponent] : nil icon:img]; [self performSelector:@selector(nextInQueue) withObject:nil afterDelay:0]; return; }
        if ([k isEqualToString:@"langs"]) { [self takeLanguages:p name:[shown lastPathComponent]]; [self performSelector:@selector(nextInQueue) withObject:nil afterDelay:0]; return; }
        if ([k isEqualToString:@"cdset"]) {      /* the other two CDs; what was chosen before stays */
            if ([queue count] || tigerPath || langPath) { [self tigerState]; [self performSelector:@selector(nextInQueue) withObject:nil afterDelay:0]; return; }
            [zone setImage:FileIcon(shown) title:[shown lastPathComponent] text:@"This disc of the Mac OS X Tiger installation CDs does not contain the needed files for Classic. Classic is on Disc 1 and its additional language support is on Disc 2." state:-1]; [self keep]; return; }
        [queue removeAllObjects];
        [self wrong:shown text:[k hasPrefix:@"intel"] ? [NSString stringWithFormat:@"This Mac OS X %@ disc came with an Intel Mac. It doesn't have Classic. Please use a Tiger disc for PowerPC Macs, like the one Apple sold in stores.", v]
            : [k hasPrefix:@"wrongdisc"] ? [NSString stringWithFormat:@"This is a Mac OS X %@ disc. Setup needs Mac OS X 10.4 Tiger.", v]
            : [k hasPrefix:@"nodisk"] ? [NSString stringWithFormat:@"The Mac OS X %@ there doesn't have the Classic of Tiger.", v] : @"This isn't a Mac OS X 10.4 Tiger disc, a disk with Tiger, or a Tiger export."];
        [popup removeFromSuperview]; popup = nil; [self keep];
    } else if (cur == MACOS9) [self examineMacOS9:p shown:shown];
}
- (void)os9:(NSString *)k shown:(NSString *)shown
{
    if ([self good:k]) { [self takeMacOS9:k]; return; }
    [self wrong:shown text:[k hasPrefix:@"cd:"] ? @"This is a Mac OS 9 install CD. Only a Mac that starts up from it can install it. Please use a Mac OS 9 installer package, or a System Folder that has been installed."
        : [k hasPrefix:@"old:"] ? [NSString stringWithFormat:@"This is %@. Classic needs Mac OS 9.1 or later.", [k substringFromIndex:4]]
        : [k hasPrefix:@"sit:"] ? @"Please unpack this archive with StuffIt Expander or The Unarchiver first, then drop what was in it." : @"There is no Mac OS 9 installer package or System Folder in this."];
    [self os9Button];
}

/* ---- installing ---- */
#ifdef CLASSICUS_INTEL
static BOOL HasPaper(void)      /* nothing to offer: it's there, or this user may not add printers */
{
    return [Run(@"/usr/bin/lpstat", [NSArray arrayWithObject:@"-v"]) rangeOfString:@"127.0.0.1:29105"].length != 0
        || ![[Run(@"/usr/bin/id", [NSArray arrayWithObject:@"-Gn"]) componentsSeparatedByCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]] containsObject:@"admin"];
}
#else
static BOOL HasPaper(void) { return [Run(@"/usr/bin/lpstat", [NSArray arrayWithObject:@"-v"]) rangeOfString:@"classicus-paper:"].length != 0; }
#endif
#ifdef CLASSICUS_INTEL
static BOOL DiskFree(void)      /* Mac OS 9 could go directly on the startup disk */
{
    NSFileManager *m = [NSFileManager defaultManager];
    return [m isWritableFileAtPath:@"/"] && ![m fileExistsAtPath:@"/System Folder"] && ![m fileExistsAtPath:@"/Applications (Mac OS 9)"];
}
- (void)place:(id)s { wantDisk = [s indexOfSelectedItem] == 1; }
#endif
- (void)paper:(id)s { wantPaper = [s state] == NSOnState; }
- (void)pageInstall
{
    NSString *t = tigerPath ? [NSString stringWithFormat:langPath ? @"From %@, with the other languages from %@" : @"From %@", tigerName ? tigerName : [tigerPath lastPathComponent], langName]
        : langPath ? [NSString stringWithFormat:@"Already installed. Its other languages are added from %@.", langName] : @"Already installed. Classicus's own parts are put in place again.";
    BOOL use = os9Path && [os9Kind isEqualToString:@"use"];
    NSString *o = use ? [NSString stringWithFormat:@"%@, %@", VersionText(SystemVersion(os9Path)), Where(os9Path)] : os9Path ? [PackageName(os9Path) hasPrefix:@"Mac OS 9 ("] ? [NSString stringWithFormat:@"%@, from \u201c%@\u201d", PackageName(os9Path), [os9Path lastPathComponent]] : [NSString stringWithFormat:@"From \u201c%@\u201d", [os9Path lastPathComponent]] : MacOS9Installed() ? @"Already on this Mac" : @"Skipped. Classic can't start until this Mac has a System Folder; open Setup again when you have one.";
    [self head:@"Ready to Install" text:
#ifdef CLASSICUS_INTEL
        [@"Setup will now install Classic for you, in the Library folder of your home folder. Nothing in Mac OS X itself is changed." stringByAppendingString:Away() ? @" Classicus itself goes into the Applications folder." : @""]];
#else
        [@"Setup will now install Classic for everyone who uses this Mac. The Finder and the Dock will restart at the end which will take a few seconds." stringByAppendingString:Away() ? @" Classicus itself goes into the Applications folder." : @""]];
#endif
    [self card:NSMakeRect(24, 108, 498, 60) image:NamedIcon(@"DVD") title:@"Classic environment" text:t zone:NO];
    [self card:NSMakeRect(24, 176, 498, 60) image:NamedIcon(os9Path ? @"SystemFolderIcon" : @"GenericFolderIcon") title:@"Mac OS 9" text:o zone:NO];
#ifdef CLASSICUS_INTEL
    if (os9Path && !use && DiskFree()) {
        NSPopUpButton *b = [[NSPopUpButton alloc] initWithFrame:NSMakeRect(130, 242, 394, 26) pullsDown:NO]; [b setFont:[NSFont systemFontOfSize:12]];
        [self label:@"Put Mac OS 9" frame:NSMakeRect(24, 247, 100, 18) size:12 bold:NO color:nil];
        [b addItemWithTitle:@"In a disk image of its own (recommended)"]; [b addItemWithTitle:[NSString stringWithFormat:@"Directly on the startup disk, \u201c%@\u201d", [[NSFileManager defaultManager] displayNameAtPath:@"/"]]];
        [b selectItemAtIndex:wantDisk]; [b setTarget:self]; [b setAction:@selector(place:)]; [page addSubview:b];
    } else wantDisk = NO;
#endif
    if (!HasPaper()) {
        static BOOL asked; if (!asked) { asked = YES; wantPaper = ![Run(@"/usr/bin/lpstat", [NSArray arrayWithObject:@"-v"]) length]; }     /* suggested on a Mac without a printer */
        paperBox = [[[NSButton alloc] initWithFrame:NSMakeRect(24, 276, 498, 20)] autorelease]; [paperBox setButtonType:NSSwitchButton]; [paperBox setFont:[NSFont systemFontOfSize:12]];
        [paperBox setTitle:@"Add \u201cClassicus Paper\u201d, a virtual printer that creates PDF export files."];
        [paperBox setState:wantPaper]; [paperBox setTarget:self]; [paperBox setAction:@selector(paper:)]; [page addSubview:paperBox];
    } else { paperBox = nil; wantPaper = NO; }
    phase = [self label:@"" frame:NSMakeRect(24, 308, 496, 18) size:12 bold:NO color:nil];
    bar = [[[NSProgressIndicator alloc] initWithFrame:NSMakeRect(24, 330, 498, 20)] autorelease]; [bar setIndeterminate:NO]; [bar setMaxValue:100]; [bar setHidden:YES]; [page addSubview:bar];
}
/* Classic must not run while its files are replaced: offer to stop it, as the Classic pane does */
- (void)stopAnswer:(NSWindow *)w code:(int)c info:(void *)i
{
    if (c != NSAlertDefaultReturn) return;
    busy = YES; stopTicks = 0; [nextButton setEnabled:NO]; [backButton setEnabled:NO]; [phase setStringValue:@"Stopping Classic\u2026 If an application asks to save a document, please answer it."];
    [[NSApp delegate] performSelector:@selector(stop:) withObject:nil afterDelay:0.3];
    [NSTimer scheduledTimerWithTimeInterval:0.5 target:self selector:@selector(stopCheck:) userInfo:nil repeats:YES];
}
- (void)stopCheck:(NSTimer *)t
{
    BOOL r = ClassicRunning();
    if (r && ++stopTicks < 270) return;
    [t invalidate]; busy = NO; [nextButton setEnabled:YES]; [backButton setEnabled:YES]; [phase setStringValue:@""];
    if (!r) [self install];
}
- (void)install
{
    if (ClassicRunning()) {
        NSBeginAlertSheet(@"Classic is running.", @"Stop Classic", @"Cancel", nil, window, self, NULL, @selector(stopAnswer:code:info:), NULL, @"Setup has to stop it before it can install. Mac OS 9 applications that are open are asked to quit first and can save their documents.");
        return;
    }
#ifdef CLASSICUS_INTEL
    NSArray *a = [NSArray arrayWithObjects:BIN(@"classicus-intel"), @"install", tigerPath ? tigerPath : @"-", os9Path && ![os9Kind isEqualToString:@"use"] ? [NSString stringWithFormat:@"%@:%@", os9Kind, os9Path] : @"-", wantPaper ? @"paper" : @"-", wantDisk ? @"disk" : @"-", langPath ? langPath : @"-", Away() ? THISAPP : @"-", [NSString stringWithFormat:@"%d", getpid()], nil];
#endif
#ifndef CLASSICUS_INTEL
    NSArray *a = [NSArray arrayWithObjects:BIN(@"classicus-setup"), @"guided", tigerPath ? tigerPath : @"-", os9Path && ![os9Kind isEqualToString:@"use"] ? [NSString stringWithFormat:@"%@:%@", os9Kind, os9Path] : @"-", wantPaper ? @"paper" : @"-", langPath ? langPath : @"-", Away() ? THISAPP : @"-", [NSString stringWithFormat:@"%d", getpid()], nil];
#endif
    [log release]; log = [[NSMutableString alloc] init]; [partial release]; partial = [[NSMutableString alloc] init]; [failure release]; failure = nil; finished = NO;
#ifdef CLASSICUS_INTEL
    {   NSPipe *p = [NSPipe pipe]; NSTask *t = [[NSTask alloc] init]; [t setLaunchPath:@"/bin/sh"]; [t setArguments:a];
        [t setStandardOutput:p]; [t setStandardInput:[NSFileHandle fileHandleWithNullDevice]]; [t launch]; out = [[p fileHandleForReading] retain]; }
#else
    {   OSStatus r; FILE *f = AsRoot(a, &r);
        if (r == errAuthorizationCanceled) return;
        if (!f) { NSBeginAlertSheet(@"Setup couldn't get permission to install.", @"OK", nil, nil, window, nil, NULL, NULL, NULL, @"Mac OS X couldn\u2019t ask for an administrator\u2019s name and password (error %d). Quit Classicus, open it again, and try again.", (int)r); return; }
        out = [[NSFileHandle alloc] initWithFileDescriptor:dup(fileno(f)) closeOnDealloc:YES]; fclose(f); }
#endif
    busy = YES; [paperBox setEnabled:NO]; [nextButton setEnabled:NO]; [backButton setEnabled:NO]; [bar setHidden:NO]; [bar setDoubleValue:0]; [phase setStringValue:@"Preparing\u2026"];
    [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(output:) name:NSFileHandleReadCompletionNotification object:out];
    [out readInBackgroundAndNotify];
}
- (void)line:(NSString *)l
{
    if ([l hasPrefix:@"PROGRESS "]) { [bar setDoubleValue:[[l substringFromIndex:9] doubleValue]]; return; }
    [log appendFormat:@"%@\n", l];
    if ([l hasPrefix:@"SAY "]) [phase setStringValue:[[l substringFromIndex:4] stringByAppendingString:@"\u2026"]];
    else if ([l hasPrefix:@"ERROR "]) { if (!failure) failure = [[l substringFromIndex:6] copy]; }
    else if ([l rangeOfString:@"ERROR: "].length) { if (!failure) failure = [[l substringFromIndex:NSMaxRange([l rangeOfString:@"ERROR: "])] copy]; }
    else if ([l hasPrefix:@"APP "]) { [appPath release]; appPath = [[l substringFromIndex:4] copy]; }
    else if ([l hasPrefix:@"OS9 "]) { [os9Kind release]; os9Kind = @"use"; [os9Path release]; os9Path = [[l substringFromIndex:4] copy]; }
    else if ([l isEqualToString:@"DONE"]) finished = YES;
}
- (void)output:(NSNotification *)n
{
    NSData *d = [[n userInfo] objectForKey:NSFileHandleNotificationDataItem]; NSRange r;
    if ([d length]) {
        NSString *s = [[[NSString alloc] initWithData:d encoding:NSUTF8StringEncoding] autorelease]; if (!s) s = [[[NSString alloc] initWithData:d encoding:NSMacOSRomanStringEncoding] autorelease];
        [partial appendString:s];
        while ((r = [partial rangeOfString:@"\n"]).length) { [self line:[partial substringToIndex:r.location]]; [partial deleteCharactersInRange:NSMakeRange(0, NSMaxRange(r))]; }
        [out readInBackgroundAndNotify]; return;
    }
    [[NSNotificationCenter defaultCenter] removeObserver:self name:NSFileHandleReadCompletionNotification object:out]; [out release]; out = nil; busy = NO;
    if (finished) {     /* on Leopard, the Finder that was restarted opens its window over ours a moment later */
        if (os9Path && [os9Kind isEqualToString:@"use"]) UseSystemFolder(os9Path);
        [self go:DONE]; [self toFront]; stopTicks = 0; doneAt = CFAbsoluteTimeGetCurrent();
        [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(behind:) name:NSApplicationDidResignActiveNotification object:nil]; return;
    }
    [paperBox setEnabled:YES]; [nextButton setEnabled:YES]; [nextButton setTitle:@"Try Again"]; [backButton setEnabled:YES]; [phase setStringValue:@"Not finished"];
    NSBeginAlertSheet(@"Classicus could not be installed.", @"OK", @"Show Log", nil, window, self, @selector(failed:code:info:), NULL, NULL, @"%@", failure ? failure : @"The installation ended unexpectedly. The log has the details.");
}
- (void)behind:(NSNotification *)n
{
    if (cur != DONE || CFAbsoluteTimeGetCurrent() - doneAt > 40 || ++stopTicks > 3) return;
    [self performSelector:@selector(toFront) withObject:nil afterDelay:1];
}
- (void)toFront { if (cur == DONE && [window isVisible]) { [NSApp activateIgnoringOtherApps:YES]; [window makeKeyAndOrderFront:nil]; } }
- (void)failed:(NSWindow *)w code:(int)c info:(void *)i
{ if (c == NSAlertAlternateReturn) [[NSWorkspace sharedWorkspace] openFile:LOGFILE withApplication:@"Console"]; }

- (void)pageDone
{
    BOOL nine = MacOS9Installed(); NSString *lang = nine ? ClassicLacksLanguage() : nil;
    if (lang) [self head:@"Classic Can't Start Yet" text:[NSString stringWithFormat:@"Mac OS 9 is in %@, and Classic doesn't have its %@ files yet. Click Tiger and use Disc 2 of the Mac OS X Tiger installation CDs, or a Mac OS X Tiger installation DVD for PowerPC Macs. An image of the disc will do, and it can be in any language.", lang, lang]];
    else [self head:@"Classicus is Ready" text:nine ? 
        @"Double-click a Mac OS 9 application and Classic will automatically start by itself. The first time, it will ask you to update the files in the System Folder. Click Update when it does."
        : @"Classic is installed. It can start as soon as this Mac has a Mac OS 9 System Folder. Open Classicus again then."];
#ifdef CLASSICUS_INTEL
    [self card:NSMakeRect(24, 108, 498, 66) image:NamedIcon(@"GenericApplicationIcon") title:@"Open Mac OS 9 applications" text:@"From the Finder, the Dock, or Spotlight. Every application will get its own icon in the Dock while it runs." zone:NO];
    {   NSString *c = ChosenSystemFolder(); NSEnumerator *e = [[[NSFileManager defaultManager] directoryContentsAtPath:Support()] objectEnumerator]; NSString *n; BOOL image = NO;
        while ((n = [e nextObject])) if ([n hasPrefix:@"Mac OS 9"] && [[n pathExtension] isEqualToString:@"sparseimage"]) image = YES;
        if (image && (!c || [c hasPrefix:@"/Volumes/"]))
            [self card:NSMakeRect(24, 182, 498, 66) image:NamedIcon(@"SystemFolderIcon") title:@"The Mac OS 9 disk" text:@"Mac OS 9 and its applications are on a separate disk image. You are able to modify it. Settings are in System Preferences > Classic." zone:NO];
        else
            [self card:NSMakeRect(24, 182, 498, 66) image:FileIcon(@"/Applications/System Preferences.app") title:@"System Preferences > Classic" text:@"Start Classic when you log in, show it in the menu bar, use the Mac OS 9 Finder, choose the System Folder, and more." zone:NO]; }
#else
    [self card:NSMakeRect(24, 108, 498, 66) image:NamedIcon(@"GenericApplicationIcon") title:@"Open Mac OS 9 applications" text:@"From the Finder, the Dock, or Spotlight. Every application will get its own icon in the Dock while it runs." zone:NO];
    [self card:NSMakeRect(24, 182, 498, 66) image:FileIcon(@"/Applications/System Preferences.app") title:@"System Preferences > Classic" text:@"Start Classic when you log in, show it in the menu bar, use the Mac OS 9 Finder, choose the System Folder, and more." zone:NO];
#endif
    [self card:NSMakeRect(24, 256, 498, 66) image:FileIcon(THISAPP) title:@"Classicus" text:@"Open it in Applications to start or stop Classic, or to come back to this Setup." zone:NO];
    if (lang) { [nextButton setTitle:@"Tiger\u2026"]; [nextButton setAction:@selector(backToTiger:)]; }
    if (!nine) { [nextButton setTitle:@"Mac OS 9\u2026"]; [nextButton setAction:@selector(backTo9:)]; }
}
- (void)backTo9:(id)s { [self go:MACOS9]; }
- (void)backToTiger:(id)s { [tigerPath release]; tigerPath = nil; [langPath release]; langPath = nil; [self go:TIGER]; }
- (void)cleanUp { NSEnumerator *e = [images objectEnumerator]; NSString *m; while ((m = [e nextObject])) Run(@"/usr/bin/hdiutil", [NSArray arrayWithObjects:@"detach", m, nil]); [images removeAllObjects]; }
static NSString *InstalledApp(NSString *copied)
{
#ifdef CLASSICUS_INTEL
    return copied ? copied : THISAPP;
#else
    return [[NSFileManager defaultManager] fileExistsAtPath:@"/Applications/Classicus.app"] ? @"/Applications/Classicus.app" : THISAPP;
#endif
}
- (void)finish:(BOOL)start     /* Classicus goes back to being invisible: only a new process can leave the Dock again */
{
    [[NSNotificationCenter defaultCenter] removeObserver:self]; [self cleanUp]; [window setDelegate:nil]; [window close];
    if (start) [NSTask launchedTaskWithLaunchPath:@"/bin/sh" arguments:[NSArray arrayWithObjects:@"-c", @"sleep 1; exec /usr/bin/open \"$0\"", InstalledApp(appPath), nil]];
#ifdef CLASSICUS_INTEL
    else if (appPath && Away() && [[NSUserDefaults standardUserDefaults] boolForKey:@"ShowClassicMenu"])     /* the one that showed the menu was replaced */
        [NSTask launchedTaskWithLaunchPath:@"/bin/sh" arguments:[NSArray arrayWithObjects:@"-c", @"sleep 1; exec \"$0/Contents/MacOS/Classicus\" -quiet", appPath, nil]];
#endif
    [NSApp terminate:nil];
}
- (BOOL)windowShouldClose:(id)w
{
    if (busy) { NSBeginAlertSheet(@"Classicus is still being installed.", @"OK", nil, nil, window, nil, NULL, NULL, NULL, @"Please wait until it has finished."); return NO; }
    [self performSelector:@selector(closeSoon) withObject:nil afterDelay:0]; return NO;
}
- (BOOL)mayQuit { if (busy) { [self windowShouldClose:nil]; return NO; } [self cleanUp]; return YES; }
- (void)closeSoon { [self finish:NO]; }
@end
@implementation SetupPage
- (BOOL)isFlipped { return YES; }
@end
