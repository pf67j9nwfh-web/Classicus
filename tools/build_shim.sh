#!/bin/sh
# Build the TBE shim (10.4 SDK, so the same binary runs on 10.4 and 10.5). Exits 1 (and removes the old one) on error.
cd "`dirname "$0"`/../src/tbeshim" && rm -f libclassicus_tbeshim.dylib
gcc -arch ppc -dynamiclib -o libclassicus_tbeshim.dylib tbeshim.c -framework Carbon -framework ApplicationServices -framework IOKit -framework CoreAudio -framework OpenGL -mmacosx-version-min=10.4 -isysroot /Developer/SDKs/MacOSX10.4u.sdk -install_name /Library/Classicus/libclassicus_tbeshim.dylib -compatibility_version 1.0 -current_version 1.0 2>&1 | grep -E 'error|Undefined|^  "' | head -8
[ -f libclassicus_tbeshim.dylib ] || { echo "BUILD FAILED"; exit 1; }
