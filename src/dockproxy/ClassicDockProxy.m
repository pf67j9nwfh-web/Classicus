/*
 * ClassicDockProxy - gives one running Mac OS 9 application a Dock icon of its own on Mac OS X 10.5, as on 10.4.
 * Classicus.app makes a small bundle per application (name, icon) and runs this inside it with
 *     ClassicDockProxy -classicpsn <hex PSN low word> -path <Mac OS 9 application path>
 * Clicking the icon brings the Mac OS 9 application to the front; Quit in its Dock menu (or Cmd-Q while the proxy
 * is active) asks the application to quit. Documents dropped on the icon open in that application.
 * Started by LaunchServices without -classicpsn (Open With), it hands the application and documents to Classicus.
 * The proxy exits when the application is gone or Classic stops.
 */
#import <Cocoa/Cocoa.h>
#include <Carbon/Carbon.h>
#include "../compat104.h"
#include <fcntl.h>
#include <unistd.h>

static NSString *psn, *appPath;
static NSMutableArray *pendingDocs;

static NSString *FifoPath(void) { return [NSString stringWithFormat:@"/tmp/classicus-%d.fifo", (int)getuid()]; }
static NSString *AppsPath(void) { return [NSString stringWithFormat:@"/tmp/classicus-%d.apps", (int)getuid()]; }
static BOOL Tell(NSString *cmd)
{
    int fd = open([FifoPath() fileSystemRepresentation], O_WRONLY | O_NONBLOCK); NSData *d; BOOL ok;
    if (fd < 0) return NO;
    d = [[cmd stringByAppendingString:@"\n"] dataUsingEncoding:NSUTF8StringEncoding];
    ok = write(fd, [d bytes], [d length]) == (ssize_t)[d length]; close(fd);
    return ok;
}
static BOOL IsFinder(void) { return [[appPath lastPathComponent] isEqualToString:@"Finder"]; }     /* the real Mac OS 9 Finder */
static BOOL StillRunning(void)
{
    NSString *s = [NSString stringWithContentsOfFile:AppsPath() encoding:NSMacOSRomanStringEncoding error:NULL];
    NSEnumerator *e = [[s componentsSeparatedByString:@"\n"] objectEnumerator]; NSString *l;
    while ((l = [e nextObject])) if ([l hasPrefix:[psn stringByAppendingString:@"\t"]]) return YES;
    return NO;
}

/* The application's own Mac OS 9 icon. 10.5 Icon Services draws Classic applications with a "not supported"
   badge, so read the icon family from the resource fork: BNDL/FREF -> 'icl8' (8-bit, system palette) + 'ICN#'
   (1-bit + mask), or 'icl4', or just 'ICN#'. */
static BOOL IsAppType(OSType t) { return t == 'APPL' || t == 'APPD' || t == 'APPC' || t == 'dfil' || t == 'cdev'; }
static SInt16 IconResID(void)   /* desk accessories use negative resource IDs */
{
    Handle bndl = Get1IndResource('BNDL', 1), fref; SInt16 i, n, local = -1; int rid = 0x10000;
    if (!bndl) return 128;
    n = Count1Resources('FREF');
    for (i = 1; i <= n && local < 0; i++)
        if ((fref = Get1IndResource('FREF', i)) && GetHandleSize(fref) >= 6 && IsAppType(*(OSType *)*fref)) local = *(SInt16 *)(*fref + 4);
    if (local >= 0) {   /* BNDL: sig(4) id(2) ntypes-1(2) { type(4) n-1(2) { local(2) res(2) }* }* */
        unsigned char *p = (unsigned char *)*bndl, *end = p + GetHandleSize(bndl); int t, nt = *(SInt16 *)(p + 6) + 1;
        p += 8;
        for (t = 0; t < nt && p + 6 <= end; t++) {
            OSType ty = *(OSType *)p; int k, cnt = *(SInt16 *)(p + 4) + 1; p += 6;
            for (k = 0; k < cnt && p + 4 <= end; k++, p += 4) if (ty == 'ICN#' && *(SInt16 *)p == local) rid = *(SInt16 *)(p + 2);
        }
    }
    return rid != 0x10000 ? (SInt16)rid : 128;
}
/* the System Resources file; French, Norwegian and Finnish have another name for it, so go by its type */
static BOOL SystemResources(NSString *folder, FSRef *r)
{
    NSEnumerator *e = [[[NSFileManager defaultManager] directoryContentsAtPath:folder] objectEnumerator]; NSString *n; FSCatalogInfo ci;
    while ((n = [e nextObject]))
        if (!FSPathMakeRef((const UInt8 *)[[folder stringByAppendingPathComponent:n] fileSystemRepresentation], r, NULL) && !FSGetCatalogInfo(r, kFSCatInfoFinderInfo | kFSCatInfoNodeFlags, &ci, NULL, NULL, NULL)
            && !(ci.nodeFlags & kFSNodeIsDirectoryMask) && ((FileInfo *)ci.finderInfo)->fileType == 'zsyr') return YES;
    return NO;
}
static NSImage *ClassicIcon(NSString *path)
{
    FSRef ref; ResFileRefNum rf; SInt16 rid, saved = CurResFile(); Handle mono, col8, col4; NSBitmapImageRep *rep; NSImage *img = nil; int x, y;
    CTabHandle clut8 = GetCTable(8), clut4 = GetCTable(4);
    if (!path || FSPathMakeRef((const UInt8 *)[path fileSystemRepresentation], &ref, NULL)) return nil;
    if ((rf = FSOpenResFile(&ref, fsRdPerm)) == -1) return nil;
    if ([[path lastPathComponent] isEqualToString:@"Finder"]) {   /* its first icon is a printer's; the real one is in System Resources */
        FSRef sr; ResFileRefNum r2 = -1; Handle h;
        if (SystemResources([path stringByDeletingLastPathComponent], &sr)
            && (r2 = FSOpenResFile(&sr, fsRdPerm)) != -1) {
            UseResFile(r2);
            if ((h = Get1Resource('icns', -3828))) img = [[[NSImage alloc] initWithData:[NSData dataWithBytes:*h length:GetHandleSize(h)]] autorelease];
            CloseResFile(r2);
            if (img) { CloseResFile(rf); UseResFile(saved); return img; }
        }
    }
    UseResFile(rf);
    rid = IconResID();
    mono = Get1Resource('ICN#', rid); col8 = Get1Resource('icl8', rid); col4 = Get1Resource('icl4', rid);
    if (mono && GetHandleSize(mono) >= 256) {
        rep = [[[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL pixelsWide:32 pixelsHigh:32 bitsPerSample:8 samplesPerPixel:4
                hasAlpha:YES isPlanar:NO colorSpaceName:NSCalibratedRGBColorSpace bytesPerRow:128 bitsPerPixel:32] autorelease];
        for (y = 0; y < 32; y++) for (x = 0; x < 32; x++) {
            unsigned char *o = [rep bitmapData] + y * 128 + x * 4, *m = (unsigned char *)*mono;
            int bit = 0x80 >> (x & 7), on = m[y * 4 + x / 8] & bit, mask = m[128 + y * 4 + x / 8] & bit;
            RGBColor c = { on ? 0 : 0xffff, on ? 0 : 0xffff, on ? 0 : 0xffff };
            if (col8 && GetHandleSize(col8) >= 1024 && clut8) c = (*clut8)->ctTable[((unsigned char *)*col8)[y * 32 + x]].rgb;
            else if (col4 && GetHandleSize(col4) >= 512 && clut4) { unsigned char b = ((unsigned char *)*col4)[y * 16 + x / 2]; c = (*clut4)->ctTable[(x & 1) ? (b & 15) : (b >> 4)].rgb; }
            o[0] = c.red >> 8; o[1] = c.green >> 8; o[2] = c.blue >> 8; o[3] = mask ? 255 : 0;
            if (!mask) o[0] = o[1] = o[2] = 0;
        }
        img = [[[NSImage alloc] initWithSize:NSMakeSize(128, 128)] autorelease];
        [img lockFocus];
        [[NSGraphicsContext currentContext] setImageInterpolation:NSImageInterpolationNone];
        [rep drawInRect:NSMakeRect(0, 0, 128, 128)];
        [img unlockFocus];
    }
    if (!img) { Handle h = Get1Resource('icns', rid); if (h && (img = [[[NSImage alloc] initWithData:[NSData dataWithBytes:*h length:GetHandleSize(h)]] autorelease])) [img setSize:NSMakeSize(128, 128)]; }
    CloseResFile(rf); UseResFile(saved);
    return img;
}

/* Apple Events sent to this proxy (AppleScript "tell application \"SimpleText\"" finds it by name) are relayed to
   the Mac OS 9 application through TruBlueEnvironment ("!aerelay"), and its reply is copied back. */
static OSErr RelayAE(const AppleEvent *ev, AppleEvent *reply, SRefCon rc)
{
    char req[128], rep[128]; Size fl = AESizeOfFlattenedDesc(ev); char *buf; FILE *f; int i; OSErr err = errAEEventNotHandled; static int seq;
    if (!psn) return errAEEventNotHandled;
    snprintf(req, sizeof req, "/tmp/classicus-%d.aereq%d.%d", (int)getuid(), (int)getpid(), seq);
    snprintf(rep, sizeof rep, "/tmp/classicus-%d.aerep%d.%d", (int)getuid(), (int)getpid(), seq++);
    unlink(rep);
    if (!(buf = malloc(fl)) || AEFlattenDesc(ev, buf, fl, &fl) || !(f = fopen(req, "wb"))) { free(buf); return err; }
    fwrite(buf, 1, fl, f); fclose(f); free(buf);
    if (!Tell([NSString stringWithFormat:@"!aerelay %s\t%s\t%@", req, rep, psn])) { unlink(req); return err; }
    for (i = 0; i < 70 && access(rep, F_OK); i++) usleep(100000);
    if ((f = fopen(rep, "rb"))) {
        long len; fseek(f, 0, SEEK_END); len = ftell(f); rewind(f);
        if (len > 0 && (buf = malloc(len))) {
            AEDesc d; long n = 0, k;
            if (fread(buf, 1, len, f) == (size_t)len && !AEUnflattenDesc(buf, &d)) {
                err = noErr;
                if (reply && reply->descriptorType != typeNull && !AECountItems(&d, &n)) for (k = 1; k <= n; k++) {
                    AEKeyword kw; AEDesc item;
                    if (!AEGetNthDesc(&d, k, typeWildCard, &kw, &item)) { AEPutParamDesc(reply, kw, &item); AEDisposeDesc(&item); }
                }
                AEDisposeDesc(&d);
            }
            free(buf);
        } else err = errAETimeout;
        fclose(f);
    } else err = errAETimeout;
    unlink(req); unlink(rep);
    return err;
}
static void InstallRelay(void)
{
    static const OSType core[] = { 'getd', 'setd', 'crel', 'clon', 'delo', 'move', 'doex', 'cnte', 'savo', 'clos', 'prnt', 0 };
    int i;
    for (i = 0; core[i]; i++) AEInstallEventHandler('core', core[i], NewAEEventHandlerUPP(RelayAE), 0, false);
    AEInstallEventHandler('core', typeWildCard, NewAEEventHandlerUPP(RelayAE), 0, false);
    AEInstallEventHandler(typeWildCard, typeWildCard, NewAEEventHandlerUPP(RelayAE), 0, false);
    AEInstallEventHandler('aevt', 'pdoc', NewAEEventHandlerUPP(RelayAE), 0, false);
}

@interface ProxyDelegate : NSObject { BOOL launched; int quitWaiting; }
@end
@implementation ProxyDelegate
- (void)forwardAndQuit:(id)x
{
    NSMutableArray *items = [NSMutableArray arrayWithObject:[NSURL fileURLWithPath:appPath]]; NSEnumerator *e = [pendingDocs objectEnumerator]; NSString *f;
    LSLaunchURLSpec sp = { 0 };
    while ((f = [e nextObject])) [items addObject:[NSURL fileURLWithPath:f]];
    if (LSFindApplicationForInfo(kLSUnknownCreator, CFSTR("net.classicus.Classicus"), NULL, NULL, &sp.appURL) || !sp.appURL) sp.appURL = (CFURLRef)[[NSURL fileURLWithPath:@"/Applications/Classicus.app"] retain];
    sp.itemURLs = (CFArrayRef)items; sp.launchFlags = kLSLaunchDefaults;
    LSOpenFromURLSpec(&sp, NULL);
    [NSApp terminate:nil];
}
static NSImage *tileIcon; static int tileSets;
/* the Dock can miss an icon set right after launch (several tiles appearing at once stayed generic): set it again a few times */
- (void)check:(NSTimer *)t { if (tileIcon && tileSets++ < 6) [NSApp setApplicationIconImage:tileIcon]; if (!StillRunning()) [NSApp terminate:nil]; }
- (void)applicationDidFinishLaunching:(NSNotification *)n
{
    if (!psn) {   /* started by LaunchServices (Open With) while the application isn't running: let Classicus open it */
        [self performSelector:@selector(forwardAndQuit:) withObject:nil afterDelay:1.0];
        return;
    }
    NSImage *icon = ClassicIcon(appPath);
    /* no icon of its own: not the Finder's for it, which is the crossed-out one of a program that can't be opened */
    if (!icon && appPath) { icon = [[NSWorkspace sharedWorkspace] iconForFileType:NSFileTypeForHFSTypeCode('APPL')]; [icon setSize:NSMakeSize(128, 128)]; }
    if (icon) { tileIcon = [icon retain]; [NSApp setApplicationIconImage:icon]; }
    {   /* and as this stand-in's own icon, for the Force Quit window and the launch animation */
        NSString *b = [[NSBundle mainBundle] bundlePath];
        if (icon && ![[NSFileManager defaultManager] fileExistsAtPath:[b stringByAppendingPathComponent:@"Icon\r"]]) [[NSWorkspace sharedWorkspace] setIcon:icon forFile:b options:0];
    }
    [NSTimer scheduledTimerWithTimeInterval:1.0 target:self selector:@selector(check:) userInfo:nil repeats:YES];
    InstallRelay();
    launched = YES;
    [[NSDistributedNotificationCenter defaultCenter] addObserver:self selector:@selector(classicHidden:) name:@"net.classicus.hidden" object:psn suspensionBehavior:NSNotificationSuspensionBehaviorDeliverImmediately];
    [[NSDistributedNotificationCenter defaultCenter] addObserver:self selector:@selector(classicShown:) name:@"net.classicus.shown" object:psn suspensionBehavior:NSNotificationSuspensionBehaviorDeliverImmediately];
    if ([NSApp isActive]) Tell([@"!front " stringByAppendingString:psn]);   /* hand the front back to Classic */
}
/* hiding: the Dock, "Hide Others" or a script hides or shows us, so do the same with the Mac OS 9 application; when Mac OS 9
   hides or shows it (its application menu), follow. The other side ignores what is already so. */
- (void)applicationDidHide:(NSNotification *)n { if (launched && psn) Tell([@"!hide " stringByAppendingString:psn]); }
- (void)applicationDidUnhide:(NSNotification *)n { if (launched && psn) Tell([@"!show " stringByAppendingString:psn]); }
- (void)classicHidden:(NSNotification *)n { if (![NSApp isHidden]) [NSApp hide:nil]; }
- (void)classicShown:(NSNotification *)n { if ([NSApp isHidden]) [NSApp unhideWithoutActivation]; }
/* the Dock icon (or Cmd-Tab) activates us: bring the Mac OS 9 application forward instead */
- (void)applicationDidBecomeActive:(NSNotification *)n { if (launched && psn) Tell([@"!front " stringByAppendingString:psn]); }
- (BOOL)applicationShouldHandleReopen:(NSApplication *)app hasVisibleWindows:(BOOL)v
{   /* a click on the Finder's icon also opens a window if it has none, as the Mac OS X Finder's does */
    Tell(IsFinder() ? @"!finderdock" : [@"!front " stringByAppendingString:psn]); return NO;
}
- (NSMenu *)applicationDockMenu:(NSApplication *)app
{
    NSMenu *m;
    if (!psn || !IsFinder()) return nil;
    m = [[[NSMenu alloc] initWithTitle:@""] autorelease];
    [[m addItemWithTitle:@"Open Mac OS 9 Finder Window" action:@selector(finderWindow:) keyEquivalent:@""] setTarget:self]; return m;
}
- (void)finderWindow:(id)s { Tell(@"!finderwin"); }
/* documents dropped on the Dock icon (or Open With this application): open them with it in Classic */
- (void)application:(NSApplication *)app openFiles:(NSArray *)files
{
    NSEnumerator *e = [files objectEnumerator]; NSString *f;
    if (!psn) { if (!pendingDocs) pendingDocs = [[NSMutableArray alloc] init]; [pendingDocs addObjectsFromArray:files];
        [app replyToOpenOrPrint:NSApplicationDelegateReplySuccess]; return; }
    while ((f = [e nextObject])) Tell([NSString stringWithFormat:@"!openwith %@\t%@", appPath, f]);
    if (psn) Tell([@"!front " stringByAppendingString:psn]);
    [app replyToOpenOrPrint:NSApplicationDelegateReplySuccess];
}
- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication *)app
{
    if (!psn) return NSTerminateNow;
    if (!StillRunning()) return NSTerminateNow;
    /* logging out: the Finder has nothing to save and ends with Classic */
    if (IsFinder() && [[[NSAppleEventManager sharedAppleEventManager] currentAppleEvent] attributeDescriptorForKeyword:'why?']) return NSTerminateNow;
    Tell([@"!quit " stringByAppendingString:psn]);   /* the application may ask to save; we exit once it is gone */
    if (quitWaiting) return NSTerminateLater;
    /* logging out, restarting or shutting down: loginwindow waits for this answer. "Cancel" would stop the log-out every
       time; answer once the application is gone, so the log-out goes on, or stops when the user cancels the Save dialog
       (loginwindow gives up by itself after a while) */
    if ([[[NSAppleEventManager sharedAppleEventManager] currentAppleEvent] attributeDescriptorForKeyword:'why?']) {
        NSTimer *t = [NSTimer timerWithTimeInterval:0.5 target:self selector:@selector(quitCheck:) userInfo:nil repeats:YES];
        quitWaiting = 1;
        Tell([@"!front " stringByAppendingString:psn]);   /* a Save dialog must be seen */
        [[NSRunLoop currentRunLoop] addTimer:t forMode:NSModalPanelRunLoopMode]; [[NSRunLoop currentRunLoop] addTimer:t forMode:NSDefaultRunLoopMode];
        return NSTerminateLater;
    }
    return NSTerminateCancel;
}
- (void)quitCheck:(NSTimer *)t
{
    BOOL gone = !StillRunning();
    if (!gone && ++quitWaiting < 180) return;
    [t invalidate]; quitWaiting = 0; [NSApp replyToApplicationShouldTerminate:gone];
}
@end

int main(int argc, char **argv)
{
    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
    NSUserDefaults *args = [NSUserDefaults standardUserDefaults];
    NSMenu *bar, *appm; NSMenuItem *it; NSString *name;
    psn = [[args stringForKey:@"classicpsn"] retain]; appPath = [[args stringForKey:@"path"] retain];
    if (!appPath) appPath = [[[[NSBundle mainBundle] infoDictionary] objectForKey:@"ClassicusApplicationPath"] retain];
    if (!psn && !appPath) return 1;
    [NSApplication sharedApplication];
    name = [[[NSBundle mainBundle] infoDictionary] objectForKey:@"CFBundleName"]; if (!name) name = @"Classic";
    bar = [[NSMenu alloc] initWithTitle:@""]; appm = [[NSMenu alloc] initWithTitle:name];
    it = [bar addItemWithTitle:name action:nil keyEquivalent:@""]; [it setSubmenu:appm];
    [appm addItemWithTitle:[@"Quit " stringByAppendingString:name] action:@selector(terminate:) keyEquivalent:@"q"];
    [NSApp setMainMenu:bar];
    [NSApp setDelegate:[[ProxyDelegate alloc] init]];
    [NSApp run];
    [pool release];
    return 0;
}
