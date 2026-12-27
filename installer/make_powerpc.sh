#!/bin/sh
# Build Classicus's parts for PowerPC Macs, on Mac OS X 10.5 (Developer Tools needed): build/PowerPC.tgz, for make_release.sh. It has the folder that
# Classicus Setup puts into /Library/Classicus, and the uninstaller. The application itself is built by src/intel/build.sh, for both kinds of Macs.
set -e
cd "`dirname "$0"`/.."; C=`pwd`; V=`cat installer/VERSION`
W=`mktemp -d /tmp/clppc.XXXXXX`; trap 'rm -rf "$W"' 0
echo "== building $V"
tools/build_shim.sh; tools/build_ui.sh; tools/build_ls.sh
gcc -arch ppc -O2 -Wall -mmacosx-version-min=10.5 -o src/startupstub/ClassicStartupStub src/startupstub/ClassicStartupStub.c -framework ApplicationServices

echo "== staging"
L=$W/out/Classicus; B=$L/share/InputManager/Classicus.bundle/Contents
mkdir -p $L/bin $B/MacOS $L/share/Paper
cp src/tbeshim/libclassicus_tbeshim.dylib src/uishim/libclassicus_ui.dylib src/uishim/libclassicus_pane.dylib src/lsshim/libclassicus_ls.dylib $L/
cp installer/classicus-setup installer/classicus-tiger installer/classicus-os9 installer/asroot.py installer/machopatch.py installer/forget_classic.py $L/bin/
gcc -arch ppc -O2 -Wall -mmacosx-version-min=10.5 -o $L/bin/gzfeed installer/gzfeed.c -lz
chmod 755 $L/bin/*
cp src/startupstub/ClassicStartupStub installer/shim.conf $L/share/
cp src/paper/classicus-paper "src/paper/Classicus Paper.ppd" $L/share/Paper/
gcc -arch ppc -O2 -Wall -bundle -mmacosx-version-min=10.5 -o $B/MacOS/Classicus src/inputmanager/ClassicusOpen.m -framework Foundation
cp src/inputmanager/Info $L/share/InputManager/Info; cp src/inputmanager/Info.plist $B/Info.plist
strip -x $L/*.dylib
echo "$V `date -u +%Y%m%d%H%M%S`" > $L/version      # tells Classicus.app whether what is installed is its own
osacompile -o "$W/out/Uninstall Classicus.app" "installer/Uninstall Classicus.applescript"
find "$W/out" -name .DS_Store -exec rm {} \;
mkdir -p build; rm -f build/PowerPC.tgz; (cd "$W/out" && COPYFILE_DISABLE=1 tar czf "$C/build/PowerPC.tgz" .); ls -la build/PowerPC.tgz
