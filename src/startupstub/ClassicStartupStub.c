/* Classicus: stands in for Classic Startup's executable on Mac OS X 10.5 (10.4's Classic Startup crashes there).
   Anything that launches Classic Startup - the Classic pane's "Start Classic when you log in" login item, an old
   alias, a script - opens Classicus.app instead, which starts Classic. The original is kept as "Classic Startup.orig". */
#include <ApplicationServices/ApplicationServices.h>
/* The Classic pane's "Hide Classic while starting": the Hide flag of the Classic Startup login item
   (loginwindow AutoLaunchedApplicationDictionary; the UI shim makes the pane use the any-host domain that 10.5 reads). */
static int HideAtLogin(void)
{
    int hide = 0; CFIndex i;
    CFArrayRef a = CFPreferencesCopyValue(CFSTR("AutoLaunchedApplicationDictionary"), CFSTR("loginwindow"),
                                          kCFPreferencesCurrentUser, kCFPreferencesAnyHost);
    if (a && CFGetTypeID(a) == CFArrayGetTypeID()) for (i = 0; i < CFArrayGetCount(a); i++) {
        CFDictionaryRef d = CFArrayGetValueAtIndex(a, i); CFStringRef path; CFBooleanRef h;
        if (CFGetTypeID(d) != CFDictionaryGetTypeID()) continue;
        path = CFDictionaryGetValue(d, CFSTR("Path")); h = CFDictionaryGetValue(d, CFSTR("Hide"));
        if (path && CFStringFind(path, CFSTR("Classic Startup.app"), 0).location != kCFNotFound && h && CFBooleanGetValue(h)) hide = 1;
    }
    if (a) CFRelease(a);
    return hide;
}
int main(int argc, char **argv)
{
    FSRef r; OSStatus e = FSPathMakeRef((const UInt8 *)"/Applications/Classicus.app", &r, NULL);
    LSLaunchFlags fl = HideAtLogin() ? (kLSLaunchAndHide | kLSLaunchDontSwitch) : kLSLaunchDefaults;
    if (!e) { LSApplicationParameters ap = { 0, fl, &r, NULL, NULL, NULL, NULL }; e = LSOpenApplication(&ap, NULL); }
    return e ? 1 : 0;
}
