/* Classicus: adds "Use the Mac OS 9 Finder" to the Advanced tab of Tiger's Classic preference pane, and on 10.4, where there is no
 * Classicus application for it, the number of colours that Mac OS 9 sees and the printer Classicus Paper.
 *
 * The setting is Apple's own, never documented: UseRealFinder in com.apple.Classic (current user, current host). By itself it
 * only gives system error 41. With Classicus the System Folder's Finder is started beside Classic Support when Classic starts
 * (see cl_real_finder in the TBE shim); a running Classic is told at once ("!finder on", "!finder off").
 *
 * The UI shim opens this library when System Preferences loads Classic.prefPane. The pane's own controls are found by their
 * action (redirectFolderAction: is "Use Mac OS 9 preferences from your home folder"), so nothing depends on positions. */
#import <Cocoa/Cocoa.h>
#include <CoreServices/CoreServices.h>
#include <Security/Authorization.h>
#include <fcntl.h>
#include <unistd.h>

#define APP CFSTR("com.apple.Classic")
#define KEY CFSTR("UseRealFinder")

@interface ClassicusPaneHelper : NSObject { NSButton *box, *paper; NSPopUpButton *colors; NSTextField *label; }
@end
@implementation ClassicusPaneHelper
static BOOL HasPaper(void);
static BOOL RealFinder(void)
{
    CFPropertyListRef v; BOOL on;
    CFPreferencesSynchronize(APP, kCFPreferencesCurrentUser, kCFPreferencesCurrentHost);
    v = CFPreferencesCopyValue(KEY, APP, kCFPreferencesCurrentUser, kCFPreferencesCurrentHost);
    on = v && ((CFGetTypeID(v) == CFBooleanGetTypeID() && CFBooleanGetValue(v)) || (CFGetTypeID(v) == CFNumberGetTypeID() && [(NSNumber *)v boolValue]));
    if (v) CFRelease(v);
    return on;
}
static NSButton *Find(NSView *v, SEL action)
{
    NSEnumerator *e; NSView *s; NSButton *b;
    if ([v isKindOfClass:[NSButton class]] && [(NSButton *)v action] == action) return (NSButton *)v;
    if ([v isKindOfClass:[NSTabView class]]) {
        NSTabViewItem *t;
        for (e = [[(NSTabView *)v tabViewItems] objectEnumerator]; (t = [e nextObject]); ) if ((b = Find([t view], action))) return b;
        return nil;
    }
    for (e = [[v subviews] objectEnumerator]; (s = [e nextObject]); ) if ((b = Find(s, action))) return b;
    return nil;
}
static BOOL Say(const char *m)
{
    char p[64]; int fd; BOOL ok; snprintf(p, sizeof p, "/tmp/classicus-%d.fifo", (int)getuid());
    if ((fd = open(p, O_WRONLY | O_NONBLOCK)) < 0) return NO;
    ok = write(fd, m, strlen(m)) > 0; close(fd); return ok;
}
static BOOL Ready(void) { char p[64]; snprintf(p, sizeof p, "/tmp/classicus-%d.ready", (int)getuid()); return access(p, F_OK) == 0; }
static NSTextField *Text(NSString *s, NSFont *f)
{
    NSTextField *t = [[NSTextField alloc] initWithFrame:NSZeroRect]; [t setStringValue:s]; [t setFont:f]; [t setEditable:NO]; [t setBordered:NO]; [t setDrawsBackground:NO]; [t sizeToFit]; return t;
}
/* 10.4: "Colors: [Millions]" and the printer, below Rebuild Desktop */
- (void)addColorsTo:(NSView *)view like:(NSButton *)ref
{
    static const struct { const char *name; int bits; } c[] = { { "Millions", 32 }, { "Thousands", 16 }, { "256 Colors", 8 }, { "16 Colors", 4 }, { "4 Grays", 2 }, { "Black and White", 1 } };
    NSButton *re = Find(view, NSSelectorFromString(@"rebuildDesktop:")); NSRect r = re ? [re frame] : [ref frame], f; int i; float y = NSMinY(r) - 36;
    [label release]; [colors release];
    label = Text(@"Colors in Mac OS 9:", [ref font]); colors = [[NSPopUpButton alloc] initWithFrame:NSMakeRect(0, 0, 150, 22) pullsDown:NO];
    [[colors cell] setControlSize:NSSmallControlSize]; [colors setFont:[NSFont systemFontOfSize:[NSFont smallSystemFontSize]]];
    for (i = 0; i < 6; i++) { [colors addItemWithTitle:[NSString stringWithUTF8String:c[i].name]]; [[colors lastItem] setTag:c[i].bits]; }
    if (y < 4) y = 4;
    f = [label frame]; f.origin = NSMakePoint(NSMinX(r) + 4, y + 4); [label setFrame:f]; [colors setFrame:NSMakeRect(NSMaxX(f) + 4, y, 150, 22)];
    [colors setToolTip:@"Some old programs want 256 colors or fewer. Mac OS X's color setting will not be modified."];
    [colors setTarget:self]; [colors setAction:@selector(color:)]; [view addSubview:label]; [view addSubview:colors];
    [paper release]; paper = [[NSButton alloc] initWithFrame:NSZeroRect]; [paper setButtonType:NSSwitchButton]; [paper setTitle:@"Printer that makes PDF files"]; [paper setFont:[ref font]];
    [[paper cell] setControlSize:[[ref cell] controlSize]]; [paper setToolTip:@"Classicus Paper: what you print on it becomes a PDF file in the folder Classicus Paper in Users/Shared."];
    [paper setTarget:self]; [paper setAction:@selector(paper:)]; [paper sizeToFit]; f = [paper frame];
    f.origin = NSMakePoint(NSMaxX([colors frame]) + 18, y + (22 - f.size.height) / 2 + 1); [paper setFrame:f]; [paper setState:HasPaper()]; [view addSubview:paper];
}
static BOOL HasPaper(void) { return access("/usr/libexec/cups/backend/classicus-paper", F_OK) == 0; }
/* adding a printer is for an administrator: the password is asked for */
- (void)paper:(id)sender
{
    BOOL on = [paper state] == NSOnState; AuthorizationRef a; FILE *f = NULL; OSStatus e; char b[256];
    char *args[] = { "/Library/Classicus/bin/asroot.py", "/Library/Classicus/bin/classicus-setup", "paper", on ? "on" : "off", NULL };
    if ((e = AuthorizationCreate(NULL, kAuthorizationEmptyEnvironment, kAuthorizationFlagDefaults, &a)) == noErr) {
        e = AuthorizationExecuteWithPrivileges(a, "/usr/bin/python", kAuthorizationFlagDefaults, args, &f);
        if (!e && f) { while (fgets(b, sizeof b, f)) NSLog(@"%s", b); fclose(f); }
        AuthorizationFree(a, kAuthorizationFlagDestroyRights);
    }
    [paper setState:HasPaper()]; if (e == errAuthorizationCanceled) return;
    if (on != HasPaper()) NSRunAlertPanel(on ? @"The printer couldn\u2019t be added." : @"The printer couldn\u2019t be removed.", @"The Console may say more.", @"OK", nil, nil);
    else if (on) NSRunAlertPanel(@"The printer \u201cClassicus Paper\u201d is ready.", @"What you print on it becomes a PDF file in the folder \u201cClassicus Paper\u201d in Users/Shared, and opens in Preview. Mac OS 9 sees it the next time Classic starts.", @"OK", nil, nil);
}
- (void)color:(id)sender { char m[24]; snprintf(m, sizeof m, "!colors %d\n", (int)[[colors selectedItem] tag]); Say(m); }
- (void)showColors
{
    BOOL on = Ready(); char p[64], b[8] = ""; int fd, n = 32, i; if (!colors) return;
    snprintf(p, sizeof p, "/tmp/classicus-%d.colors", (int)getuid());
    if (on && (fd = open(p, O_RDONLY)) >= 0) { if (read(fd, b, 7) > 0) n = atoi(b); close(fd); }
    [colors setEnabled:on]; i = [colors indexOfItemWithTag:n]; if (i >= 0 && i != [colors indexOfSelectedItem]) [colors selectItemAtIndex:i];
}
- (void)look:(NSTimer *)t
{
    NSEnumerator *e = [[NSApp windows] objectEnumerator]; NSWindow *w; NSButton *ref = nil; NSRect r, f; NSView *in;
    while (!ref && (w = [e nextObject])) ref = Find([w contentView], NSSelectorFromString(@"redirectFolderAction:"));
    if (!ref) return;
    in = [ref superview];
    if (box && [box superview] == in) { if (paper && ![[NSApp keyWindow] attachedSheet]) [paper setState:HasPaper()]; [box setState:RealFinder() ? NSOnState : NSOffState]; [self showColors]; return; }     /* also in the background: Classicus can turn it on */
    [box release];
    box = [[NSButton alloc] initWithFrame:NSZeroRect];
    [box setButtonType:NSSwitchButton]; [box setTitle:@"Use the Mac OS 9 Finder"]; [box setFont:[ref font]];
    [[box cell] setControlSize:[[ref cell] controlSize]];
    [box setToolTip:@"Runs the Finder of your Mac OS 9 System Folder in Classic, with its windows and menus."];
    [box setTarget:self]; [box setAction:@selector(toggle:)]; [box sizeToFit];
    [ref sizeToFit];
    r = [ref frame]; f = [box frame];
    f.origin.x = NSMaxX(r) + 18; f.origin.y = r.origin.y + (r.size.height - f.size.height) / 2;
    if (NSMaxX(f) > NSMaxX([in bounds]) - 8) f.origin.x = NSMaxX([in bounds]) - 8 - f.size.width;
    [box setFrame:f]; [box setAutoresizingMask:[ref autoresizingMask]];
    [box setState:RealFinder() ? NSOnState : NSOffState];
    [in addSubview:box];
    { SInt32 v = 0; Gestalt(gestaltSystemVersion, &v); if (v < 0x1050) { [self addColorsTo:in like:ref]; [self showColors]; } }
}
- (void)toggle:(id)sender
{
    BOOL on = [box state] == NSOnState;
    CFPreferencesSetValue(KEY, on ? kCFBooleanTrue : NULL, APP, kCFPreferencesCurrentUser, kCFPreferencesCurrentHost);
    CFPreferencesSynchronize(APP, kCFPreferencesCurrentUser, kCFPreferencesCurrentHost);
    if (Ready()) Say(on ? "!finder on\n" : "!finder off\n");
}
@end

/* called by the UI shim, on the main thread */
void classicus_pane_start(void)
{
    static ClassicusPaneHelper *h; NSTimer *t;
    if (h) return;
    h = [[ClassicusPaneHelper alloc] init];
    t = [NSTimer timerWithTimeInterval:0.5 target:h selector:@selector(look:) userInfo:nil repeats:YES];
    [[NSRunLoop currentRunLoop] addTimer:t forMode:NSDefaultRunLoopMode];
    [t setFireDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
}
