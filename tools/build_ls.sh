#!/bin/sh
# Build the LaunchServices shim (10.5)
cd "`dirname "$0"`/../src/lsshim" && rm -f libclassicus_ls.dylib
gcc -arch ppc -O1 -dynamiclib -o libclassicus_ls.dylib lsshim.c -framework Carbon -framework ApplicationServices -mmacosx-version-min=10.4 -isysroot /Developer/SDKs/MacOSX10.4u.sdk -install_name /Library/Classicus/libclassicus_ls.dylib -compatibility_version 1.0 -current_version 1.0 2>&1 | grep -E 'error|Undefined|^  "' | head
[ -f libclassicus_ls.dylib ] || { echo "BUILD FAILED"; exit 1; }
