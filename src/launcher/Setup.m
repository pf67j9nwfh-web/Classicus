/* Classicus Setup: guides through what Classicus needs that isn't part of it - Apple's Classic environment from a Mac OS X
 * 10.4 Tiger disc, disc image, disk or Tiger Export, and a Mac OS 9 System Folder - and installs it.
 * Opens by itself when Classic isn't installed yet, and from Classicus's window at any time. The work is done by
 * /Library/Classicus/bin/classicus-setup guided (as root) and classicus-tiger. */
#import "Setup.h"
#include <sys/param.h>
#include <sys/mount.h>
#include <Security/Authorization.h>
#include <unistd.h>

#define BIN @"/Library/Classicus/bin/"
#define CSAPP @"/System/Library/CoreServices/Classic Startup.app/Contents/"
#define OS9_URL @"http://www.macintoshrepository.org/1262-mac-os-9-2-2-classic-multilingual-dvd-installer-for-panther-and-tiger"
enum { WELCOME, TIGER, MACOS9, INSTALL, DONE, NPAGES };
static NSString *kNames[NPAGES] = { @"Welcome", @"Tiger", @"Mac OS 9", @"Install", @"Done" };

BOOL ClassicInstalled(void)
{
    NSFileManager *fm = [NSFileManager defaultManager];
    return [fm fileExistsAtPath:CSAPP @"MacOS/Classic Startup.tiger"] && [fm fileExistsAtPath:CSAPP @"Resources/TruBlueEnvironment.orig"];
}
/* ---- Mac OS 9 System Folders on this Mac's disks ----
   Any name, any disk Classic can write to. The Finder file is called Finder in every language; the System file isn't, so go by its type. */
static OSType ItemType(NSString *p)
{
    FSRef r; FSCatalogInfo ci;
    if (FSPathMakeRef((const UInt8 *)[p fileSystemRepresentation], &r, NULL) || FSGetCatalogInfo(&r, kFSCatInfoFinderInfo | kFSCatInfoNodeFlags, &ci, NULL, NULL, NULL) || (ci.nodeFlags & kFSNodeIsDirectoryMask)) return 0;
    return ((FileInfo *)ci.finderInfo)->fileType;
}
static NSString *SystemFile(NSString *folder)
{
    NSEnumerator *e; NSString *n;
    if (ItemType([folder stringByAppendingPathComponent:@"Finder"]) != 'FNDR') return nil;
    if (ItemType(n = [folder stringByAppendingPathComponent:@"System"]) == 'zsys') return n;
    for (e = [[[NSFileManager defaultManager] contentsOfDirectoryAtPath:folder error:NULL] objectEnumerator]; (n = [e nextObject]); )
        if (ItemType([folder stringByAppendingPathComponent:n]) == 'zsys') return [folder stringByAppendingPathComponent:n];
    return nil;
}
static BOOL Writable(NSString *p) { struct statfs f; return !statfs([p fileSystemRepresentation], &f) && !(f.f_flags & MNT_RDONLY) && !strcmp(f.f_fstypename, "hfs"); }
/* its version, as in 0x0922, or 0 */
static int SystemVersion(NSString *folder)
{
    FSRef r; ResFileRefNum f, old = CurResFile(); Handle h; int v = 0; NSString *s = SystemFile(folder);
    if (!s || FSPathMakeRef((const UInt8 *)[s fileSystemRepresentation], &r, NULL)) return 0;
    SetResLoad(false); f = FSOpenResFile(&r, fsRdPerm); SetResLoad(true);
    if (f != -1) { UseResFile(f); if ((h = Get1Resource('vers', 1)) && GetHandleSize(h) >= 2) v = (((unsigned char *)*h)[0] << 8) | ((unsigned char *)*h)[1]; CloseResFile(f); }
    UseResFile(old); return v;
}
static NSString *VersionText(int v) { return !v ? @"Mac OS 9" : v & 15 ? [NSString stringWithFormat:@"Mac OS %x.%x.%x", v >> 8, (v >> 4) & 15, v & 15] : [NSString stringWithFormat:@"Mac OS %x.%x", v >> 8, (v >> 4) & 15]; }
static NSString *Volume(NSString *p)     /* the name of the disk a path is on */
{
    FSRef r; FSCatalogInfo ci; HFSUniStr255 n;
    if (FSPathMakeRef((const UInt8 *)[p fileSystemRepresentation], &r, NULL) || FSGetCatalogInfo(&r, kFSCatInfoVolume, &ci, NULL, NULL, NULL) || FSGetVolumeInfo(ci.volume, 0, NULL, kFSVolInfoNone, NULL, &n, NULL)) return @"";
    return [NSString stringWithCharacters:n.unicode length:n.length];
}
/* System Folders in p: p itself, or down to depth levels in it */
static void FindSystemFolders(NSString *p, int depth, NSMutableArray *a)
{
    NSFileManager *fm = [NSFileManager defaultManager]; NSEnumerator *e; NSString *n, *q;
    if (SystemFile(p)) { if (![a containsObject:p]) [a addObject:p]; return; }
    if (!depth) return;
    for (e = [[fm contentsOfDirectoryAtPath:p error:NULL] objectEnumerator]; (n = [e nextObject]); ) {
        if ([n hasPrefix:@"."] || [[n pathExtension] isEqualToString:@"app"] || [[n pathExtension] isEqualToString:@"pkg"] || ([p isEqualToString:@"/"] && [[NSArray arrayWithObjects:@"net", @"home", @"dev", @"Network", @"Volumes", nil] containsObject:n])) continue;
        q = [p stringByAppendingPathComponent:n];
        if ([[[fm fileAttributesAtPath:q traverseLink:NO] fileType] isEqualToString:NSFileTypeDirectory]) FindSystemFolders(q, depth - 1, a);
    }
}
static NSString *ChosenSystemFolder(void)     /* as the Classic pane saves it; it may be on a disk that isn't there */
{
    NSDictionary *d = [(id)CFPreferencesCopyValue(CFSTR("SystemFolder"), CFSTR("com.apple.Classic"), kCFPreferencesCurrentUser, kCFPreferencesCurrentHost) autorelease];
    NSString *p = [d isKindOfClass:[NSDictionary class]] ? [d objectForKey:@"FullPath"] : nil; return [p isKindOfClass:[NSString class]] ? p : nil;
}
NSArray *SystemFolders(void)     /* that Classic can use, the chosen one first */
{
    NSMutableArray *a = [NSMutableArray array]; NSEnumerator *e; NSString *v = ChosenSystemFolder(); int i;
    if (v) FindSystemFolders(v, 0, a);
    FindSystemFolders(@"/System Folder", 0, a); FindSystemFolders(@"/", 1, a);
    for (e = [[[NSWorkspace sharedWorkspace] mountedLocalVolumePaths] objectEnumerator]; (v = [e nextObject]); ) if (![v isEqualToString:@"/"] && Writable(v)) FindSystemFolders(v, 1, a);
    for (i = [a count] - 1; i >= 0; i--) { int n = SystemVersion([a objectAtIndex:i]); if (n && n < 0x0910) [a removeObjectAtIndex:i]; }
    return a;
}
BOOL MacOS9Installed(void)
{
    NSString *c = ChosenSystemFolder(); NSDictionary *d; NSData *al; Handle h = NULL; FSRef r; Boolean ch; OSStatus e;
    if ((c && SystemFile(c)) || [SystemFolders() count]) return YES;
    /* the chosen one may be on a disk or disk image that its alias can mount (Classic Startup does the same) */
    d = [(id)CFPreferencesCopyValue(CFSTR("SystemFolder"), CFSTR("com.apple.Classic"), kCFPreferencesCurrentUser, kCFPreferencesCurrentHost) autorelease];
    al = c ? [d objectForKey:@"AliasRecord"] : nil;
    if (![al isKindOfClass:[NSData class]] || PtrToHand([al bytes], &h, [al length])) return NO;
    e = FSResolveAliasWithMountFlags(NULL, (AliasHandle)h, &r, &ch, 0); DisposeHandle(h); return e == noErr;
}
/* choose a System Folder, exactly as the Classic pane does */
void UseSystemFolder(NSString *p)
{
    FSRef r; FSCatalogInfo ci; AliasHandle al = NULL; struct statfs f; NSDictionary *d; NSNumber *dir, *vol; CFStringRef app = CFSTR("com.apple.Classic");
    if (FSPathMakeRef((const UInt8 *)[p fileSystemRepresentation], &r, NULL) || FSGetCatalogInfo(&r, kFSCatInfoNodeID | kFSCatInfoVolume, &ci, NULL, NULL, NULL) || FSNewAlias(NULL, &r, &al) || statfs([p fileSystemRepresentation], &f)) return;
    dir = [NSNumber numberWithUnsignedInt:ci.nodeID]; vol = [NSNumber numberWithInt:ci.volume];
    d = [NSDictionary dictionaryWithObjectsAndKeys:[NSData dataWithBytes:*al length:GetHandleSize((Handle)al)], @"AliasRecord", p, @"FullPath", [NSString stringWithUTF8String:f.f_mntfromname], @"DeviceName", dir, @"DirID", vol, @"VRefNum", nil];
    DisposeHandle((Handle)al);
    CFPreferencesSetValue(CFSTR("SystemFolder"), (CFDictionaryRef)d, app, kCFPreferencesCurrentUser, kCFPreferencesCurrentHost);
    CFPreferencesSetValue(CFSTR("BlessedDirID"), (CFNumberRef)dir, app, kCFPreferencesCurrentUser, kCFPreferencesCurrentHost);
    CFPreferencesSetValue(CFSTR("SystemVRefNum"), (CFNumberRef)vol, app, kCFPreferencesCurrentUser, kCFPreferencesCurrentHost);
    CFPreferencesSynchronize(app, kCFPreferencesCurrentUser, kCFPreferencesCurrentHost);
}
void ChooseSystemFolderIfNone(void) { NSArray *a; if (!ChosenSystemFolder() && [(a = SystemFolders()) count]) UseSystemFolder([a objectAtIndex:0]); }
static NSString *Run(NSString *tool, NSArray *args)     /* output of a short command */
{
    NSTask *t = [[[NSTask alloc] init] autorelease]; NSPipe *p = [NSPipe pipe]; NSData *d;
    if (![[NSFileManager defaultManager] isExecutableFileAtPath:tool]) return @"";
    [t setLaunchPath:tool]; [t setArguments:args]; [t setStandardOutput:p]; [t setStandardError:[NSFileHandle fileHandleWithNullDevice]]; [t setStandardInput:[NSFileHandle fileHandleWithNullDevice]];
    [t launch]; d = [[p fileHandleForReading] readDataToEndOfFile]; [t waitUntilExit];
    return [[[NSString alloc] initWithData:d encoding:NSUTF8StringEncoding] autorelease];
}

/* ---- views ---- */
@interface SetupBackground : NSView { @public int page; NSImage *icon; } @end
@implementation SetupBackground
- (BOOL)isFlipped { return YES; }
- (void)drawRect:(NSRect)r
{
    NSRect b = [self bounds], s = b; int i; NSGradient *g;
    [[NSColor whiteColor] set]; NSRectFill(b);
    s.size.width = 196; [[NSColor colorWithCalibratedRed:.839 green:.866 blue:.898 alpha:1] set]; NSRectFill(s);
    [[NSColor colorWithCalibratedWhite:.65 alpha:1] set]; NSRectFill(NSMakeRect(196, 0, 1, b.size.height));
    [[NSColor colorWithCalibratedWhite:.85 alpha:1] set]; NSRectFill(NSMakeRect(197, b.size.height - 57, b.size.width, 1));
    [icon setFlipped:YES]; [icon drawInRect:NSMakeRect(18, 22, 64, 64) fromRect:NSZeroRect operation:NSCompositeSourceOver fraction:1];
    [@"Classicus Setup" drawAtPoint:NSMakePoint(20, 96) withAttributes:[NSDictionary dictionaryWithObjectsAndKeys:[NSFont boldSystemFontOfSize:14], NSFontAttributeName, nil]];
    for (i = 0; i < NPAGES; i++) {
        NSRect row = NSMakeRect(0, 132 + i * 28, 196, 24), c = NSMakeRect(20, 136 + i * 28, 16, 16); BOOL cur = i == page; NSColor *tc; NSString *n;
        if (cur) { g = [[[NSGradient alloc] initWithStartingColor:[NSColor colorWithCalibratedRed:.36 green:.58 blue:.84 alpha:1] endingColor:[NSColor colorWithCalibratedRed:.10 green:.34 blue:.70 alpha:1]] autorelease]; [g drawInRect:row angle:90]; }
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
@interface SetupCard : NSView { @public NSImage *image; NSString *title, *text; BOOL zone, hot; int state; id target; } @end   /* state: 0, 1 ok, -1 wrong */
@implementation SetupCard
- (BOOL)isFlipped { return YES; }
- (void)dealloc { [image release]; [title release]; [text release]; [super dealloc]; }
- (void)setImage:(NSImage *)i title:(NSString *)t text:(NSString *)x state:(int)s
{ if (i != image) { [image release]; image = [i retain]; } if (t != title) { [title release]; title = [t copy]; } if (x != text) { [text release]; text = [x copy]; } state = s; [self setNeedsDisplay:YES]; }
- (void)drawRect:(NSRect)r
{
    NSRect b = NSInsetRect([self bounds], 1.5, 1.5); NSBezierPath *p = [NSBezierPath bezierPathWithRoundedRect:b xRadius:7 yRadius:7]; float iw = zone ? 48 : 32, x = 14 + iw + 12, y; NSRect tr; NSMutableParagraphStyle *ps = [[[NSMutableParagraphStyle alloc] init] autorelease];
    NSDictionary *a1, *a2; NSSize s2;
    [[NSColor colorWithCalibratedWhite:hot ? .88 : .955 alpha:1] set]; [p fill];
    if (zone) { CGFloat d[2] = { 6, 4 }; [p setLineDash:d count:2 phase:0]; [p setLineWidth:hot ? 2 : 1.5];
        [(state > 0 ? [NSColor colorWithCalibratedRed:.25 green:.62 blue:.22 alpha:1] : state < 0 ? [NSColor colorWithCalibratedRed:.80 green:.20 blue:.15 alpha:1] : [NSColor colorWithCalibratedWhite:.6 alpha:1]) set]; [p stroke]; }
    [image setFlipped:YES]; [image drawInRect:NSMakeRect(14, (b.size.height + 3 - iw) / 2, iw, iw) fromRect:NSZeroRect operation:NSCompositeSourceOver fraction:1];
    [ps setLineBreakMode:NSLineBreakByWordWrapping];
    a1 = [NSDictionary dictionaryWithObjectsAndKeys:[NSFont boldSystemFontOfSize:12], NSFontAttributeName, nil];
    a2 = [NSDictionary dictionaryWithObjectsAndKeys:[NSFont systemFontOfSize:11], NSFontAttributeName, state < 0 ? [NSColor colorWithCalibratedRed:.65 green:.12 blue:.08 alpha:1] : [NSColor colorWithCalibratedWhite:.3 alpha:1], NSForegroundColorAttributeName, ps, NSParagraphStyleAttributeName, nil];
    tr = NSMakeRect(x, 0, b.size.width - x - 12, 200); s2 = [text boundingRectWithSize:tr.size options:NSStringDrawingUsesLineFragmentOrigin attributes:a2].size;
    y = (b.size.height + 3 - 17 - s2.height) / 2; [title drawAtPoint:NSMakePoint(x, y) withAttributes:a1];
    tr.origin.y = y + 17; tr.size.height = s2.height + 2; [text drawWithRect:tr options:NSStringDrawingUsesLineFragmentOrigin attributes:a2];
}
- (NSDragOperation)draggingEntered:(id <NSDraggingInfo>)i { hot = YES; [self setNeedsDisplay:YES]; return NSDragOperationCopy; }
- (void)draggingExited:(id <NSDraggingInfo>)i { hot = NO; [self setNeedsDisplay:YES]; }
- (BOOL)prepareForDragOperation:(id <NSDraggingInfo>)i { hot = NO; [self setNeedsDisplay:YES]; return YES; }
- (BOOL)performDragOperation:(id <NSDraggingInfo>)i
{
    NSArray *f = [[i draggingPasteboard] propertyListForType:NSFilenamesPboardType];
    if ([f count]) [target performSelector:@selector(choose:) withObject:[f objectAtIndex:0] afterDelay:0.05];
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
        images = [[NSMutableArray alloc] init];
        [self go:WELCOME];
    }
    { ProcessSerialNumber me = { 0, kCurrentProcess }; TransformProcessType(&me, kProcessTransformToForegroundApplication); SetFrontProcess(&me); }   /* Dock icon and menu bar while Setup is open */
    [NSApp activateIgnoringOtherApps:YES]; [window makeKeyAndOrderFront:nil];
}
- (BOOL)isOpen { return [window isVisible]; }

- (void)go:(int)n
{
    NSString *fwd = n == WELCOME ? @"Get Started" : n == INSTALL ? @"Install" : n == DONE ? @"Start Classic" : @"Continue";
    back->page = cur = n; [page removeFromSuperview]; [nextButton removeFromSuperview]; [backButton removeFromSuperview]; zone = nil; bar = nil; phase = nil;
    page = [[[SetupPage alloc] initWithFrame:NSMakeRect(197, 0, 547, 429)] autorelease]; [back addSubview:page];
    nextButton = [self button:fwd action:@selector(next:) x:730 y:440 in:back]; [nextButton setKeyEquivalent:@"\r"];
    backButton = [self button:n == DONE ? @"Close" : @"Go Back" action:@selector(previous:) x:[nextButton frame].origin.x y:440 in:back];
    if (n == WELCOME) [backButton setHidden:YES];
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

- (void)pageWelcome
{
    [self head:@"Welcome to Classicus!" text:@"Classicus brings the Classic environment back, so Mac OS 9 applications run next to your Mac OS X applications on Leopard. Setup needs two things from you:"];
    [self card:NSMakeRect(24, 116, 498, 66) image:NamedIcon(@"DVD") title:@"Mac OS X 10.4 Tiger, for its Classic environment" text:@"The Tiger install DVD, a disc image of it (.iso, .cdr, .dmg or .toast), a disk with Tiger on it, or an export from a Mac that runs Tiger." zone:NO];
    [self card:NSMakeRect(24, 190, 498, 66) image:NamedIcon(@"GenericFolderIcon") title:@"A Mac OS 9 System Folder" text:@"If a disk of this Mac has one, Setup finds it. If not, Setup can install it from a Mac OS 9 package, or you can skip that." zone:NO];
    [self card:NSMakeRect(24, 264, 498, 66) image:NamedIcon(@"LockedIcon") title:@"An administrator password" text:@"Classic is a part of the system. Classicus can be removed again completely; your files and Mac OS 9 are left alone." zone:NO];
    [self label:@"Classicus itself contains no Apple software. This takes a few minutes." frame:NSMakeRect(24, 342, 496, 18) size:11 bold:NO color:GREY];
}

/* ---- Tiger ---- */
- (void)tigerState
{
    if (tigerPath) {
        NSString *v = [tigerKind length] > 5 ? [tigerKind substringFromIndex:5] : @"", *n = tigerName ? tigerName : [tigerPath lastPathComponent];
        [zone setImage:FileIcon(tigerIcon ? tigerIcon : tigerPath) title:n text:[tigerKind hasPrefix:@"disc"] ? [NSString stringWithFormat:@"Mac OS X %@ install disc. It has Classic.", v] : [tigerKind hasPrefix:@"disk"] ? [NSString stringWithFormat:@"A disk with Mac OS X %@. It has Classic.", v] : @"An export from a Mac with Tiger." state:1];
    } else if (ClassicInstalled()) [zone setImage:NamedIcon(@"GenericApplicationIcon") title:@"The Classic environment is already installed" text:@"Just continue. To install it again, drop a Tiger disc here." state:1];
    else [zone setImage:NamedIcon(@"DVD") title:@"Drop the Tiger disc or disc image here" text:@"The disc itself, a disc image (.iso, .cdr, .dmg, .toast), a disk with Tiger, or \u201cClassicus Tiger Export.cpgz\u201d" state:0];
    [nextButton setEnabled:tigerPath != nil || ClassicInstalled()];
}
- (void)pageTiger
{
    [self head:@"Mac OS X 10.4 Tiger" text:@"Classic comes from Tiger. Any Tiger for PowerPC Macs will do, 10.4 to 10.4.11. Discs that came with Intel Macs don't have Classic."];
    zone = [self card:NSMakeRect(24, 108, 498, 92) image:nil title:@"" text:@"" zone:YES];
    [self button:@"Choose\u2026" action:@selector(browse:) x:526 y:204 in:page];
    [self label:@"Have a Mac that runs Tiger?" frame:NSMakeRect(24, 258, 496, 18) size:12 bold:YES color:nil];
    [self label:@"Copy the Tiger Export Kit to it and double-click \u201cExport from Tiger.command\u201d there. Then drop the \u201cClassicus Tiger Export.cpgz\u201d it makes here instead of a disc." frame:NSMakeRect(24, 278, 496, 48) size:11 bold:NO color:GREY];
    [self button:@"Show Tiger Export Kit" action:@selector(showKit:) x:526 y:324 in:page];
    [self tigerState];
    if (!tigerPath && !ClassicInstalled()) [self performSelector:@selector(scan) withObject:nil afterDelay:0.1];
}
- (void)showKit:(id)s { [[NSWorkspace sharedWorkspace] selectFile:@"/Library/Classicus/Export Kits/Tiger Export Kit" inFileViewerRootedAtPath:@""]; }
static NSString *CheckTiger(NSString *p) { NSString *k = Run(@"/bin/sh", [NSArray arrayWithObjects:BIN @"classicus-tiger", @"check", p, nil]); return [k stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]]; }

/* ---- Mac OS 9 ----
   What a dropped item is good for: "use" a System Folder that stays where it is; "folder" one on a read-only disk, to copy; "pkg" an
   installer package and "arc" an archive with one, "arcf" with a System Folder (see classicus-os9); "cd" a Mac OS 9 install CD, whose own System Folder is only for starting
   up from the CD; "old" a System Folder before 9.1; "sit" an archive that has to be unpacked first */
static NSString *CheckMacOS9(NSString *p)
{
    NSFileManager *fm = [NSFileManager defaultManager]; NSMutableArray *a = [NSMutableArray array]; NSString *f, *k; BOOL dir = NO;
    if (![fm fileExistsAtPath:p isDirectory:&dir]) return nil;
    if (dir) FindSystemFolders(p, 2, a);
    if ([a count]) {
        int v = SystemVersion(f = [a objectAtIndex:0]);
        if (v && v < 0x0910) return [@"old:" stringByAppendingString:VersionText(v)];
        if (Writable(f)) return [@"use:" stringByAppendingString:f];
        if (![fm fileExistsAtPath:[p stringByAppendingPathComponent:@"Mac OS Install"]] && ![fm fileExistsAtPath:[p stringByAppendingPathComponent:@"Software Installers"]]) return [@"folder:" stringByAppendingString:f];
    }
    k = [Run(@"/usr/bin/python", [NSArray arrayWithObjects:BIN @"classicus-os9", @"look", p, nil]) stringByTrimmingCharactersInSet:[NSCharacterSet newlineCharacterSet]];
    if ([k hasPrefix:@"pkg:"] || [k hasPrefix:@"arc"] || [k hasPrefix:@"sit:"]) return k;
    return [a count] ? @"cd:" : nil;
}
static NSString *Where(NSString *f) { return [NSString stringWithFormat:@"\u201c%@\u201d on the disk \u201c%@\u201d", [f lastPathComponent], Volume(f)]; }
- (void)os9State
{
    NSArray *have = SystemFolders(); unsigned i; NSString *use;
    if (!os9Path && [have count]) { [os9Kind release]; os9Kind = @"use"; os9Path = [[have objectAtIndex:0] copy]; }
    use = os9Path && [os9Kind isEqualToString:@"use"] ? os9Path : nil;
    if (use) {
        [zone setImage:NamedIcon(@"SystemFolderIcon") title:[VersionText(SystemVersion(use)) stringByAppendingString:@" is already there"] text:[Where(use) stringByAppendingString:@". There is nothing to install, just continue."] state:1];
        if (![have containsObject:use]) have = [[NSArray arrayWithObject:use] arrayByAddingObjectsFromArray:have];
    } else if (os9Path) [zone setImage:FileIcon(os9Path) title:[os9Path lastPathComponent] text:[os9Kind isEqualToString:@"folder"] ? [NSString stringWithFormat:@"%@, %@. Setup copies it to this Mac's startup disk.", VersionText(SystemVersion(os9Path)), Where(os9Path)] : @"This has Mac OS 9 in it. Setup installs it on this Mac's startup disk." state:1];
    else [zone setImage:NamedIcon(@"GenericFolderIcon") title:@"Drop Mac OS 9 here" text:@"A Mac OS 9 installer package, also zipped or on a disc image, or a disk or folder with a System Folder" state:0];
    [popup removeFromSuperview]; popup = nil;
    if (use && [have count] > 1) {      /* several: choose one */
        popup = [[[NSPopUpButton alloc] initWithFrame:NSMakeRect(22, 207, 390, 26) pullsDown:NO] autorelease]; [popup setFont:[NSFont systemFontOfSize:12]];
        for (i = 0; i < [have count]; i++) { NSString *f = [have objectAtIndex:i];
            [[popup menu] addItemWithTitle:[NSString stringWithFormat:@"%@: %@ (%@)", Volume(f), [f lastPathComponent], VersionText(SystemVersion(f))] action:NULL keyEquivalent:@""]; [[popup lastItem] setRepresentedObject:f]; if ([f isEqualToString:use]) [popup selectItem:[popup lastItem]]; }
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
    [self label:@"It is on the Mac OS 9 or software restore discs of older Macs. The Macintosh Repository, a website that isn't connected with Classicus or Apple, keeps installer packages in several languages. Mac OS 9 is still Apple's software: use a copy you have a licence for." frame:NSMakeRect(24, 270, 496, 60) size:11 bold:NO color:GREY];
    [self label:@"If Safari can't open the page, download the package on another computer and copy it here." frame:NSMakeRect(24, 334, 496, 18) size:11 bold:NO color:GREY];
    [self button:@"Open Web Page" action:@selector(openWeb:) x:526 y:356 in:page]; [self button:@"Copy Address" action:@selector(copyWeb:) x:396 y:356 in:page];
    if (os9Path && [os9Kind isEqualToString:@"use"] && !SystemFile(os9Path)) { [os9Path release]; os9Path = nil; }     /* its disk has gone */
    [self os9State];
    if (!os9Path) [self performSelector:@selector(scan) withObject:nil afterDelay:0.1];
}
- (void)openWeb:(id)s { [[NSWorkspace sharedWorkspace] openURL:[NSURL URLWithString:OS9_URL]]; }
- (void)copyWeb:(id)s { NSPasteboard *p = [NSPasteboard generalPasteboard]; [p declareTypes:[NSArray arrayWithObject:NSStringPboardType] owner:nil]; [p setString:OS9_URL forType:NSStringPboardType]; }

/* ---- choosing ---- */
- (void)browse:(id)s
{
    NSOpenPanel *o = [NSOpenPanel openPanel]; [o setCanChooseDirectories:YES]; [o setCanChooseFiles:YES]; [o setPrompt:@"Choose"];
    [o setMessage:cur == TIGER ? @"Choose the Tiger disc, a disc image of it, a disk with Tiger, or a Tiger export." : @"Choose a Mac OS 9 installer package, an archive or disc image with one, or a disk or folder with a System Folder."];
    [o beginSheetForDirectory:nil file:nil types:nil modalForWindow:window modalDelegate:self didEndSelector:@selector(browsed:code:info:) contextInfo:NULL];
}
- (void)browsed:(NSOpenPanel *)o code:(int)c info:(void *)i { if (c == NSOKButton) { [o orderOut:nil]; [self choose:[o filename]]; } }
- (void)scan      /* a disc that is in already */
{
    NSEnumerator *e; NSString *v; int at = cur;
    if (busy || (cur != TIGER && cur != MACOS9) || (cur == TIGER ? tigerPath : os9Path)) return;
    for (e = [[[NSWorkspace sharedWorkspace] mountedLocalVolumePaths] objectEnumerator]; (v = [e nextObject]) && cur == at; ) {
        if ([v isEqualToString:@"/"]) continue;
        if (cur == TIGER) { NSString *k = CheckTiger(v); if ([k hasPrefix:@"disc"] || [k hasPrefix:@"disk"]) { [self takeTiger:v kind:k name:nil icon:nil]; return; } }
        else { NSString *k = CheckMacOS9(v); if ([self good:k]) { [self takeMacOS9:k]; return; } }
    }
}
- (void)mounted:(NSNotification *)n { if (!busy) [self performSelector:@selector(scan) withObject:nil afterDelay:1]; }
- (void)takeTiger:(NSString *)p kind:(NSString *)k name:(NSString *)n icon:(NSString *)i
{
    [tigerPath release]; tigerPath = [p copy]; [tigerKind release]; tigerKind = [k copy]; [tigerName release]; tigerName = [n copy]; [tigerIcon release]; tigerIcon = [i copy];
    if (cur == TIGER) [self tigerState];
}
- (BOOL)good:(NSString *)k { return [k hasPrefix:@"use:"] || [k hasPrefix:@"folder:"] || [k hasPrefix:@"pkg:"] || [k hasPrefix:@"arc"]; }
- (void)takeMacOS9:(NSString *)k
{
    NSRange r = [k rangeOfString:@":"]; [os9Kind release]; os9Kind = [[k substringToIndex:r.location] copy]; [os9Path release]; os9Path = [[k substringFromIndex:r.location + 1] copy];
    if (cur == MACOS9) [self os9State];
}
- (void)wrong:(NSString *)p text:(NSString *)t { if (cur == TIGER) { [tigerPath release]; tigerPath = nil; } else { [os9Path release]; os9Path = nil; }  [zone setImage:FileIcon(p) title:[p lastPathComponent] text:t state:-1]; }
- (void)choose:(NSString *)p
{
    NSString *e = [[p pathExtension] lowercaseString];
    if (busy) return;
    if ([[NSArray arrayWithObjects:@"iso", @"cdr", @"dmg", @"toast", @"img", @"dvdr", nil] containsObject:e]) {
        busy = YES; [nextButton setEnabled:NO]; [backButton setEnabled:NO];
        [zone setImage:FileIcon(p) title:[p lastPathComponent] text:@"Opening the disc image\u2026" state:0];
        [NSThread detachNewThreadSelector:@selector(attach:) toTarget:self withObject:p];
    } else if (cur == MACOS9 && [[[[NSFileManager defaultManager] fileAttributesAtPath:p traverseLink:YES] fileType] isEqualToString:NSFileTypeRegular]) {     /* a big archive takes a while */
        busy = YES; [nextButton setEnabled:NO]; [backButton setEnabled:NO]; [popup setEnabled:NO];
        [zone setImage:FileIcon(p) title:[p lastPathComponent] text:@"Looking inside. This can take a minute\u2026" state:0];
        [NSThread detachNewThreadSelector:@selector(lookInside:) toTarget:self withObject:p];
    } else { [zone setImage:FileIcon(p) title:[p lastPathComponent] text:@"Looking inside\u2026" state:0]; [zone display]; [self examine:p image:nil]; }
}
- (void)lookInside:(NSString *)p     /* own thread */
{
    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init]; NSString *k = CheckMacOS9(p);
    [self performSelectorOnMainThread:@selector(lookedInside:) withObject:[NSArray arrayWithObjects:p, k ? k : @"", nil] waitUntilDone:NO]; [pool release];
}
- (void)lookedInside:(NSArray *)a { busy = NO; [backButton setEnabled:YES]; [popup setEnabled:YES]; [self os9:[a objectAtIndex:1] shown:[a objectAtIndex:0]]; }
- (void)attach:(NSString *)p     /* own thread */
{
    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init]; NSString *mp = nil; int t;
    for (t = 0; t < 2 && !mp; t++) {      /* a .toast without a header needs to be told that it is a raw image */
        NSMutableArray *a = [NSMutableArray arrayWithObjects:@"attach", @"-readonly", @"-nobrowse", @"-noautoopen", @"-noverify", @"-plist", nil]; NSDictionary *d, *q; NSEnumerator *e; NSString *o;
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
    if (![m length]) { [self wrong:p text:@"This disc image can't be opened. If it opens in the Finder, open it there; Setup will find it by itself."]; [self keep]; return; }
    [images addObject:m]; [self examine:m image:p];
}
- (void)keep { if (cur == TIGER) [nextButton setEnabled:tigerPath != nil || ClassicInstalled()]; }
- (void)examine:(NSString *)p image:(NSString *)img
{
    NSString *shown = img ? img : p;
    if (cur == TIGER) {
        NSString *k = CheckTiger(p), *v = [k rangeOfString:@" "].length ? [k substringFromIndex:[k rangeOfString:@" "].location + 1] : @"";
        if ([k hasPrefix:@"disc"] || [k hasPrefix:@"disk"] || [k isEqualToString:@"export"]) { [self takeTiger:p kind:k name:img ? [img lastPathComponent] : nil icon:img]; return; }
        [self wrong:shown text:[k hasPrefix:@"intel"] ? [NSString stringWithFormat:@"This Mac OS X %@ disc came with an Intel Mac. It doesn't have Classic. Please use a Tiger disc for PowerPC Macs, like the one Apple sold in stores.", v]
            : [k hasPrefix:@"wrongdisc"] ? [NSString stringWithFormat:@"This is a Mac OS X %@ disc. Setup needs Mac OS X 10.4 Tiger.", v]
            : [k hasPrefix:@"nodisk"] ? [NSString stringWithFormat:@"The Mac OS X %@ there doesn't have the Classic of Tiger.", v] : @"This isn't a Mac OS X 10.4 Tiger disc, a disk with Tiger, or a Tiger export."];
        [self keep];
    } else if (cur == MACOS9) [self os9:CheckMacOS9(p) shown:shown];
}
- (void)os9:(NSString *)k shown:(NSString *)shown
{
    if (([k hasPrefix:@"pkg:"] || [k hasPrefix:@"arc:"]) && SystemFile(@"/System Folder")) {     /* it would be mixed into that one */
        [self wrong:shown text:@"The startup disk already has a System Folder, and installing would mix the two. Click Skip to keep it, or rename it first and choose this again."]; [self os9Button]; return; }
    if ([self good:k]) { [self takeMacOS9:k]; return; }
    [self wrong:shown text:[k hasPrefix:@"cd:"] ? @"This is a Mac OS 9 install CD. Only a Mac that starts up from it can install it. Please use a Mac OS 9 installer package, or a System Folder that has been installed."
        : [k hasPrefix:@"old:"] ? [NSString stringWithFormat:@"This is %@. Classic needs Mac OS 9.1 or later.", [k substringFromIndex:4]]
        : [k hasPrefix:@"sit:"] ? @"Please unpack this archive with StuffIt Expander first, then drop what was in it." : @"There is no Mac OS 9 installer package or System Folder in this."];
    [self os9Button];
}

/* ---- installing ---- */
static BOOL HasPaper(void) { return [Run(@"/usr/bin/lpstat", [NSArray arrayWithObject:@"-v"]) rangeOfString:@"classicus-paper:"].length != 0; }
- (void)paper:(id)s { wantPaper = [s state] == NSOnState; }
- (void)pageInstall
{
    NSString *t = tigerPath ? [NSString stringWithFormat:@"From %@", tigerName ? tigerName : [tigerPath lastPathComponent]] : @"Already installed. Classicus's own parts are put in place again.";
    BOOL use = os9Path && [os9Kind isEqualToString:@"use"];
    NSString *o = use ? [NSString stringWithFormat:@"%@, %@", VersionText(SystemVersion(os9Path)), Where(os9Path)] : os9Path ? [NSString stringWithFormat:@"From %@", [os9Path lastPathComponent]] : MacOS9Installed() ? @"Already on this Mac" : @"Skipped. Classic can't start until this Mac has a System Folder; open Setup again when you have one.";
    [self head:@"Ready to Install" text:@"Setup will now install Classic for everyone who uses this Mac. The Finder and the Dock restart at the end, which takes a few seconds."];
    [self card:NSMakeRect(24, 108, 498, 60) image:NamedIcon(@"DVD") title:@"Classic environment" text:t zone:NO];
    [self card:NSMakeRect(24, 176, 498, 60) image:NamedIcon(os9Path ? @"SystemFolderIcon" : @"GenericFolderIcon") title:@"Mac OS 9" text:o zone:NO];
    if (!HasPaper()) {
        static BOOL asked; if (!asked) { asked = YES; wantPaper = ![Run(@"/usr/bin/lpstat", [NSArray arrayWithObject:@"-v"]) length]; }     /* suggested on a Mac without a printer */
        paperBox = [[[NSButton alloc] initWithFrame:NSMakeRect(24, 246, 498, 20)] autorelease]; [paperBox setButtonType:NSSwitchButton]; [paperBox setFont:[NSFont systemFontOfSize:12]];
        [paperBox setTitle:@"Add \u201cClassicus Paper\u201d, a printer that makes PDF files instead of printing"];
        [paperBox setState:wantPaper]; [paperBox setTarget:self]; [paperBox setAction:@selector(paper:)]; [page addSubview:paperBox];
    } else { paperBox = nil; wantPaper = NO; }
    phase = [self label:@"" frame:NSMakeRect(24, 278, 496, 18) size:12 bold:NO color:nil];
    bar = [[[NSProgressIndicator alloc] initWithFrame:NSMakeRect(24, 300, 498, 20)] autorelease]; [bar setIndeterminate:NO]; [bar setMaxValue:100]; [bar setHidden:YES]; [page addSubview:bar];
}
/* Classic must not run while its files are replaced: offer to stop it, as the Classic pane does */
- (void)stopAnswer:(NSWindow *)w code:(int)c info:(void *)i
{
    if (c != NSAlertDefaultReturn) return;
    busy = YES; stopTicks = 0; [nextButton setEnabled:NO]; [backButton setEnabled:NO]; [phase setStringValue:@"Stopping Classic\u2026"];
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
    NSString *tool = @"/usr/bin/python"; NSArray *a = [NSArray arrayWithObjects:BIN @"asroot.py", BIN @"classicus-setup", @"guided", tigerPath ? tigerPath : @"-", os9Path && ![os9Kind isEqualToString:@"use"] ? [NSString stringWithFormat:@"%@:%@", os9Kind, os9Path] : @"-", wantPaper ? @"paper" : @"-", nil];
    if (ClassicInstalled() && !tigerPath && !os9Path) { }    /* repairs */
    [log release]; log = [[NSMutableString alloc] init]; [partial release]; partial = [[NSMutableString alloc] init]; [failure release]; failure = nil; finished = NO;
    if (getenv("CLASSICUS_SETUP_SUDO")) {     /* for testing: administrator without a password dialog */
        NSPipe *p = [NSPipe pipe]; NSTask *t = [[NSTask alloc] init]; [t setLaunchPath:@"/usr/bin/sudo"]; [t setArguments:[[NSArray arrayWithObject:tool] arrayByAddingObjectsFromArray:a]];
        [t setStandardOutput:p]; [t setStandardInput:[NSFileHandle fileHandleWithNullDevice]]; [t launch]; out = [[p fileHandleForReading] retain];
    } else {
        AuthorizationRef au; FILE *f = NULL; const char *v[10]; unsigned i; OSStatus r;
        for (i = 0; i < [a count]; i++) v[i] = [[a objectAtIndex:i] fileSystemRepresentation]; v[i] = NULL;
        r = AuthorizationCreate(NULL, kAuthorizationEmptyEnvironment, kAuthorizationFlagDefaults, &au);
        if (!r) {     /* asks for an administrator's name and password */
            r = AuthorizationExecuteWithPrivileges(au, [tool fileSystemRepresentation], kAuthorizationFlagDefaults, (char * const *)v, &f);
            AuthorizationFree(au, kAuthorizationFlagDefaults);
        }
        if (r == errAuthorizationCanceled) return;
        if (r || !f) { NSBeginAlertSheet(@"Setup couldn't get permission to install.", @"OK", nil, nil, window, nil, NULL, NULL, NULL, @"Mac OS X couldn\u2019t ask for an administrator\u2019s name and password (error %d). Quit Classicus, open it again from the Applications folder, and try again.", (int)r); return; }
        out = [[NSFileHandle alloc] initWithFileDescriptor:dup(fileno(f)) closeOnDealloc:YES]; fclose(f);
    }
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
    if (finished) {     /* the Finder that was restarted opens its window over ours a moment later */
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
{ if (c == NSAlertAlternateReturn) [[NSWorkspace sharedWorkspace] openFile:@"/var/log/classicus_install.log" withApplication:@"Console"]; }

- (void)pageDone
{
    BOOL nine = MacOS9Installed();
    [self head:@"Classicus is Ready" text:nine ? @"Double-click a Mac OS 9 application, and Classic starts by itself. The first time, it asks to update files in the System Folder: click Update." : @"Classic is installed. It can start as soon as this Mac has a Mac OS 9 System Folder. Open Classicus again then."];
    [self card:NSMakeRect(24, 108, 498, 66) image:NamedIcon(@"GenericApplicationIcon") title:@"Open Mac OS 9 applications" text:@"From the Finder, the Dock or Spotlight. Each one gets its own icon in the Dock while it runs." zone:NO];
    [self card:NSMakeRect(24, 182, 498, 66) image:FileIcon(@"/Applications/System Preferences.app") title:@"System Preferences > Classic" text:@"Start Classic when you log in, show it in the menu bar, use the Mac OS 9 Finder, choose the System Folder, and more." zone:NO];
    [self card:NSMakeRect(24, 256, 498, 66) image:FileIcon(@"/Applications/Classicus.app") title:@"Classicus" text:@"Open it in Applications to start or stop Classic, or to come back to this Setup." zone:NO];
    if (!nine) { [nextButton setTitle:@"Mac OS 9\u2026"]; [nextButton setAction:@selector(backTo9:)]; }
}
- (void)backTo9:(id)s { [self go:MACOS9]; }
- (void)cleanUp { NSEnumerator *e = [images objectEnumerator]; NSString *m; while ((m = [e nextObject])) Run(@"/usr/bin/hdiutil", [NSArray arrayWithObjects:@"detach", m, nil]); [images removeAllObjects]; }
- (void)finish:(BOOL)start     /* Classicus goes back to being invisible: only a new process can leave the Dock again */
{
    [[NSNotificationCenter defaultCenter] removeObserver:self]; [self cleanUp]; [window setDelegate:nil]; [window close];
    if (start) [NSTask launchedTaskWithLaunchPath:@"/bin/sh" arguments:[NSArray arrayWithObjects:@"-c", @"sleep 1; exec /usr/bin/open /Applications/Classicus.app", nil]];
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
