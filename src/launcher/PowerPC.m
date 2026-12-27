/* Classicus on a PowerPC Mac with Mac OS X 10.4, which has Classic: it only adds to it. There is no window to choose anything in, just the question
   and the administrator's password; classicus-setup does the work. (With 10.5 the Classicus of Classicus.m and Setup.m runs.) */
#import "Setup.h"
#include <unistd.h>
#include <Security/Authorization.h>
#define SETUP [[[NSBundle mainBundle] resourcePath] stringByAppendingPathComponent:@"PowerPC/Classicus/bin/classicus-setup"]
static NSWindow *Working(void)
{
    NSWindow *w = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 360, 84) styleMask:NSTitledWindowMask backing:NSBackingStoreBuffered defer:NO]; NSTextField *t = [[[NSTextField alloc] initWithFrame:NSMakeRect(20, 48, 320, 18)] autorelease];
    NSProgressIndicator *b = [[[NSProgressIndicator alloc] initWithFrame:NSMakeRect(18, 20, 324, 20)] autorelease];
    [t setStringValue:@"Adding Classicus to Classic\u2026"]; [t setEditable:NO]; [t setBordered:NO]; [t setDrawsBackground:NO]; [[w contentView] addSubview:t]; [[w contentView] addSubview:b];
    [w setTitle:@"Classicus"]; [w center]; [w makeKeyAndOrderFront:nil]; [b setIndeterminate:YES]; [b setUsesThreadedAnimation:YES]; [b startAnimation:nil]; [w display]; return w;
}
static void Add(void)
{
    OSStatus r; FILE *f; char l[2000], *e; NSString *why = nil; BOOL done = NO; NSWindow *w;
    if (ClassicRunning()) { NSRunAlertPanel(@"Classic is running.", @"Stop it in System Preferences > Classic, then open Classicus again.", @"OK", nil, nil); return; }
    f = AsRoot([NSArray arrayWithObjects:SETUP, @"guided", @"-", @"-", @"-", @"-", @"-", [NSString stringWithFormat:@"%d", getpid()], nil], &r);
    if (r == errAuthorizationCanceled) return;
    if (!f) { NSRunAlertPanel(@"Setup couldn't get permission to install.", @"Mac OS X couldn\u2019t ask for an administrator\u2019s name and password (error %d). Quit Classicus, open it again, and try again.", @"OK", nil, nil, (int)r); return; }
    w = Working();
    while (fgets(l, sizeof l, f)) { l[strcspn(l, "\n")] = 0; if (!strcmp(l, "DONE")) done = YES; else if (!why && (e = strstr(l, "ERROR: "))) why = [NSString stringWithUTF8String:e + 7]; }
    fclose(f); [w close];
    if (done) NSRunAlertPanel(@"Classicus has been added to Classic.", @"The Mac OS 9 Finder, the colors of Mac OS 9 and a printer that makes PDF files are in System Preferences > Classic > Advanced.", @"OK", nil, nil);
    else NSRunAlertPanel(@"Classicus could not be installed.", @"%@", @"OK", nil, nil, why ? why : @"The installation ended unexpectedly. The log is /var/log/classicus_install.log.");
}
int TigerMain(void)
{
    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init]; SInt32 v = 0; ProcessSerialNumber me = { 0, kCurrentProcess }; [NSApplication sharedApplication];
    Gestalt(gestaltSystemVersion, &v); TransformProcessType(&me, kProcessTransformToForegroundApplication); [NSApp activateIgnoringOtherApps:YES];
    if (v < 0x1040) NSRunAlertPanel(@"This Mac is too old for Classicus.", @"It needs Mac OS X 10.4 or 10.5. Earlier versions have Classic already: look in System Preferences > Classic.", @"OK", nil, nil);
    else if (!Outdated()) {
        NSInteger r = NSRunAlertPanel(@"Classicus has been added to Classic already.", @"The Mac OS 9 Finder, the colors of Mac OS 9 and a printer that makes PDF files are in System Preferences > Classic > Advanced.", @"Open Classic Preferences", @"OK", @"Install Again");
        if (r == NSAlertDefaultReturn) [[NSWorkspace sharedWorkspace] openFile:@"/System/Library/PreferencePanes/Classic.prefPane"]; else if (r == NSAlertOtherReturn) Add();
    } else if (NSRunAlertPanel(@"Add Classicus to Classic?", @"Mac OS X 10.4 has Classic already. Classicus adds the Mac OS 9 Finder, 16 and fewer colors, and changes of colors that leave Mac OS X alone. It asks for an administrator\u2019s password.", @"Install", @"Cancel", nil) == NSAlertDefaultReturn) Add();
    [pool release]; return 0;
}
