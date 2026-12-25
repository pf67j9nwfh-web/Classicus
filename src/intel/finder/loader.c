/* What the scripting addition itself is: it only loads hook.dylib next to it. Mac OS X 10.4 unloads a scripting addition again after looking at
   it, and the hooks must stay. */
#include <Carbon/Carbon.h>
#include <dlfcn.h>
#include <stdio.h>
#include <string.h>
#include "../../compat104.h"
/* the Apple Event's handler (named in Info.plist). The work is done when the library loads; this only answers. */
OSErr ClassicusLoad(const AppleEvent *ev, AppleEvent *reply, SRefCon c) { return noErr; }
__attribute__((constructor)) static void load(void)
{
    Dl_info d; char p[1200]; char *s;
    if (!dladdr((const void *)load, &d) || !d.dli_fname || strlen(d.dli_fname) > 1000) return;
    strcpy(p, d.dli_fname); if (!(s = strrchr(p, '/'))) return;
    strcpy(s + 1, "hook.dylib"); dlopen(p, RTLD_NOW | RTLD_LOCAL);
}
