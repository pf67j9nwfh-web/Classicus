/* Classicus input manager: Mac OS X 10.5 loads input managers from /Library/InputManagers into every Cocoa application.
   This one only loads the Classicus LaunchServices shim (libclassicus_ls.dylib), so Mac OS 9 applications and documents
   opened by any Cocoa application (NSWorkspace, LSOpen*) go to Classic, not only those opened in the Finder and Dock.
   The shim does nothing unless an open fails with "Classic is no longer supported" (-10828).
   Switch off with: sudo touch /Library/Classicus/ls.off */
#import <Foundation/Foundation.h>
#include <dlfcn.h>
#include <unistd.h>
@interface ClassicusOpen : NSObject
@end
@implementation ClassicusOpen
+ (void)load
{
    if (access("/Library/Classicus/ls.off", F_OK) == 0) return;
    if (dlopen("/Library/Classicus/libclassicus_ls.dylib", RTLD_NOW | RTLD_NOLOAD)) return;   /* Finder etc. already have it */
    dlopen("/Library/Classicus/libclassicus_ls.dylib", RTLD_NOW);
}
@end
