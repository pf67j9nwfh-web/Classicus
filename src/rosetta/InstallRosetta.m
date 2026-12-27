/* Install Rosetta: does nothing itself. It is a PowerPC program, so when it is opened on a Mac with Snow Leopard that has no Rosetta yet, Mac OS X asks
   whether to install Rosetta, and gets it from Apple. Classicus Setup opens it when Rosetta is missing. */
#import <Cocoa/Cocoa.h>
#import <Carbon/Carbon.h>
#include <sys/sysctl.h>
int main(int argc, char **argv)
{
    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init]; int native = 1; size_t z = sizeof native; NSEnumerator *e; NSDictionary *d;
    ProcessSerialNumber me = { 0, kCurrentProcess };
    [NSApplication sharedApplication];
    if (sysctlbyname("sysctl.proc_native", &native, &z, NULL, 0)) native = 1;
    for (e = [[[NSWorkspace sharedWorkspace] launchedApplications] objectEnumerator]; (d = [e nextObject]); )     /* Setup sees by itself that Rosetta is there */
        if ([[d objectForKey:@"NSApplicationBundleIdentifier"] isEqualToString:@"net.classicus.Classicus"]) {
            ProcessSerialNumber s = { [[d objectForKey:@"NSApplicationProcessSerialNumberHigh"] unsignedLongValue], [[d objectForKey:@"NSApplicationProcessSerialNumberLow"] unsignedLongValue] };
            SetFrontProcess(&s); [pool release]; return 0; }
    TransformProcessType(&me, kProcessTransformToForegroundApplication); [NSApp activateIgnoringOtherApps:YES];
    if (native) NSRunAlertPanel(@"This Mac doesn't need Rosetta.", @"It has a PowerPC processor. Rosetta is for Macs with an Intel processor.", @"OK", nil, nil);
    else NSRunAlertPanel(@"Rosetta is installed.", @"This Mac can run PowerPC applications. You can open Classicus now.", @"OK", nil, nil);
    [pool release]; return 0;
}
