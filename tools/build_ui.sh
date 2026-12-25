#!/bin/sh
# Build the UI shim (for Classic.prefPane, Classic.menu and Classic Startup)
cd "`dirname "$0"`/../src/uishim" && rm -f libclassicus_ui.dylib
gcc -arch ppc -dynamiclib -O1 -o libclassicus_ui.dylib uishim.c -framework Carbon -framework ApplicationServices -mmacosx-version-min=10.4 -isysroot /Developer/SDKs/MacOSX10.4u.sdk -install_name /Library/Classicus/libclassicus_ui.dylib -compatibility_version 1.0 -current_version 1.0 2>&1 | grep -E 'error|Undefined|^  "' | head
[ -f libclassicus_ui.dylib ] || { echo "BUILD FAILED"; exit 1; }
rm -f libclassicus_pane.dylib
gcc -arch ppc -dynamiclib -O1 -Wall -o libclassicus_pane.dylib pane.m -framework Security -framework Cocoa -framework CoreServices -mmacosx-version-min=10.4 -isysroot /Developer/SDKs/MacOSX10.4u.sdk -install_name /Library/Classicus/libclassicus_pane.dylib -compatibility_version 1.0 -current_version 1.0 2>&1 | grep -E 'error|Undefined|^  "' | head
[ -f libclassicus_pane.dylib ] || { echo "BUILD FAILED"; exit 1; }
