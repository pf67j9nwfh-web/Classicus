/* The PowerPC half of Classicus.app on the disk image. On a PowerPC Mac Classic needs parts in /Library and /System, which an
   application can't just carry along: open the installer package that is inside this application. It puts the PowerPC
   version of Classicus into Applications. (On an Intel Mac the Intel half runs, and needs no installer.) */
#import <Cocoa/Cocoa.h>
#import <Carbon/Carbon.h>

int main(int argc, char **argv)
{
    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init]; SInt32 v = 0; [NSApplication sharedApplication];
    NSString *pkg = [[[NSBundle mainBundle] resourcePath] stringByAppendingPathComponent:@"PowerPC/Classicus.pkg"]; ProcessSerialNumber me = { 0, kCurrentProcess };
    Gestalt(gestaltSystemVersion, &v); TransformProcessType(&me, kProcessTransformToForegroundApplication); [NSApp activateIgnoringOtherApps:YES];
    if (v < 0x1040) NSRunAlertPanel(@"This Mac is too old for Classicus.", @"It needs Mac OS X 10.4 or 10.5. Earlier versions have Classic already: look in System Preferences > Classic.", @"OK", nil, nil);
    else if (![[NSFileManager defaultManager] fileExistsAtPath:pkg]) NSRunAlertPanel(@"This copy of Classicus is for Intel Macs.", @"Please get the complete disk image: it has the installer for PowerPC Macs in it.", @"OK", nil, nil);
    else if (v < 0x1050 ? NSRunAlertPanel(@"Add Classicus to Classic?", @"Mac OS X 10.4 has Classic already. Classicus adds the Mac OS 9 Finder, 16 and fewer colors, and changes of colors that leave Mac OS X alone. An installer puts it in place. It asks for an administrator\u2019s password.", @"Install", @"Cancel", nil) == NSAlertDefaultReturn
        : NSRunAlertPanel(@"Install Classicus?", @"On a PowerPC Mac an installer puts the parts of Classicus in place. It asks for an administrator\u2019s password. Then Classicus Setup opens.", @"Install", @"Cancel", nil) == NSAlertDefaultReturn)
        [[NSWorkspace sharedWorkspace] openFile:pkg withApplication:@"Installer"];
    [pool release]; return 0;
}
