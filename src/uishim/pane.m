/* Classicus: adds "Use the Mac OS 9 Finder" to the Advanced tab of Tiger's Classic preference pane.
 *
 * The setting is Apple's own, never documented: UseRealFinder in com.apple.Classic (current user, current host). By itself it
 * only gives system error 41. With Classicus the System Folder's Finder is started beside Classic Support when Classic starts
 * (see cl_real_finder in the TBE shim); a running Classic is told at once ("!finder on", "!finder off").
 *
 * The UI shim opens this library when System Preferences loads Classic.prefPane. The pane's own controls are found by their
 * action (redirectFolderAction: is "Use Mac OS 9 preferences from your home folder"), so nothing depends on positions. */
#import <Cocoa/Cocoa.h>
#include <fcntl.h>
#include <unistd.h>

#define APP CFSTR("com.apple.Classic")
#define KEY CFSTR("UseRealFinder")

@interface ClassicusPaneHelper : NSObject { NSButton *box; }
@end
@implementation ClassicusPaneHelper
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
- (void)look:(NSTimer *)t
{
    NSEnumerator *e = [[NSApp windows] objectEnumerator]; NSWindow *w; NSButton *ref = nil; NSRect r, f; NSView *in;
    while (!ref && (w = [e nextObject])) ref = Find([w contentView], NSSelectorFromString(@"redirectFolderAction:"));
    if (!ref) return;
    in = [ref superview];
    if (box && [box superview] == in) { [box setState:RealFinder() ? NSOnState : NSOffState]; return; }     /* also in the background: Classicus can turn it on */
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
}
- (void)toggle:(id)sender
{
    BOOL on = [box state] == NSOnState; int uid = getuid();
    CFPreferencesSetValue(KEY, on ? kCFBooleanTrue : NULL, APP, kCFPreferencesCurrentUser, kCFPreferencesCurrentHost);
    CFPreferencesSynchronize(APP, kCFPreferencesCurrentUser, kCFPreferencesCurrentHost);
    if ([[NSFileManager defaultManager] fileExistsAtPath:[NSString stringWithFormat:@"/tmp/classicus-%d.ready", uid]]) {
        char p[64]; int fd; snprintf(p, sizeof p, "/tmp/classicus-%d.fifo", uid);
        if ((fd = open(p, O_WRONLY | O_NONBLOCK)) >= 0) { const char *m = on ? "!finder on\n" : "!finder off\n"; write(fd, m, strlen(m)); close(fd); }
    }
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
