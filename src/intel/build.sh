#!/bin/sh
# Build Classicus.app, on Mac OS X 10.6 with Xcode 3 and its 10.4u and 10.5 SDKs:   src/intel/build.sh  ->  build/intel/Classicus.app
# It is for both kinds of Macs, but on PowerPC Macs it needs the parts that installer/make_powerpc.sh makes. installer/make_release.sh puts both together.
set -e
cd "`dirname "$0"`/../.."; C=`pwd`; I=$C/src/intel; V=`cat installer/VERSION`; A="$C/build/intel/Classicus.app"; R="$A/Contents/Resources"
S4="-mmacosx-version-min=10.4 -isysroot /Developer/SDKs/MacOSX10.4u.sdk"; S5="-mmacosx-version-min=10.5 -isysroot /Developer/SDKs/MacOSX10.5.sdk"
PPC="gcc-4.0 -w -arch ppc $S4"
quiet() { grep -v "ld: warning: object file compiled with -mlong-branch" || true; }
rm -rf build/intel; mkdir -p "$A/Contents/MacOS" "$R"
echo "== engine"
E="gcc-4.2 -mmacosx-version-min=10.4 -isysroot /Developer/SDKs/MacOSX10.5.sdk -std=gnu99 -O2 -Wall -Wno-unused-value -Wno-deprecated-declarations -DHAVE_JIT"
# two engines in one file, of which Mac OS X takes the one for the processor: 64-bit, and 32-bit for the Core Solo and Core Duo
$E -arch x86_64 -o build/intel/e64 $I/engine.c $I/interp.c $I/jit.c $I/vec.c $I/net.c -mssse3
$E -arch i386 -o build/intel/e32 $I/engine.c $I/interp.c $I/jit32.c $I/vec.c $I/net.c -msse3 -mfpmath=sse -fno-strict-aliasing
lipo -create -output "$R/engine" build/intel/e64 build/intel/e32; rm build/intel/e64 build/intel/e32
echo "== PowerPC parts"
$PPC -O1 -std=gnu99 -dynamiclib -o "$R/rhost.dylib" $I/rhost.c $I/desktop.c -framework CoreServices -framework IOKit -Wl,-seg1addr,0x5d000000 2>&1 | quiet
$PPC -O1 -dynamiclib -o "$R/libclassicus_tbeshim.dylib" src/tbeshim/tbeshim.c -framework Carbon -framework ApplicationServices -framework IOKit -framework CoreAudio -framework OpenGL -Wl,-seg1addr,0x5c000000 2>&1 | quiet
$PPC -O1 -dynamiclib -o "$R/libclassicus_ui.dylib" src/uishim/uishim.c -framework Carbon -framework ApplicationServices 2>&1 | quiet
$PPC -O2 -std=gnu99 -o "$R/ClassicDockProxy" src/dockproxy/ClassicDockProxy.m -framework Cocoa -framework Carbon 2>&1 | quiet
echo "== Finder hook and preference pane"
X="$R/Classicus.osax/Contents"; mkdir -p "$X/MacOS"; sed "s,@VERSION@,$V,g" $I/finder/Info.plist > "$X/Info.plist"
for f in "loader.c -bundle Classicus" "hook.c -dynamiclib hook.dylib"; do set -- $f
gcc-4.2 -arch x86_64 $S5 -O2 -w $2 -o "$X/MacOS/1" $I/finder/$1 -framework Carbon
gcc-4.0 -arch i386 -arch ppc $S4 -std=gnu99 -O2 -w $2 -o "$X/MacOS/2" $I/finder/$1 -framework Carbon
lipo -create -output "$X/MacOS/$3" "$X/MacOS/1" "$X/MacOS/2"; rm "$X/MacOS/1" "$X/MacOS/2"; done
gcc-4.0 -arch i386 $S4 -O2 -w -o "$R/classicus-hook" $I/finder/hookagent.c -framework Carbon
X="$R/Classic.prefPane/Contents"; mkdir -p "$X/MacOS"; sed "s,@VERSION@,$V,g" $I/pane/Info.plist > "$X/Info.plist"
gcc-4.2 -arch x86_64 $S5 -std=gnu99 -fobjc-gc -O2 -w -bundle -o "$X/MacOS/1" $I/pane/Pane.m -framework Cocoa -framework Carbon -framework PreferencePanes
gcc-4.0 -arch i386 $S4 -std=gnu99 -O2 -w -bundle -o "$X/MacOS/2" $I/pane/Pane.m src/compat104.m -framework Cocoa -framework Carbon -framework PreferencePanes
lipo -create -output "$X/MacOS/Classic" "$X/MacOS/1" "$X/MacOS/2"; rm "$X/MacOS/1" "$X/MacOS/2"
echo "== application"
gcc-4.0 -w -arch i386 -O2 -std=gnu99 -DCLASSICUS_INTEL $S4 -o build/intel/i386 src/launcher/Classicus.m src/launcher/Setup.m src/compat104.m -framework Cocoa -framework Carbon -framework Security
gcc-4.0 -w -arch ppc -O2 -std=gnu99 $S4 -o build/intel/ppc src/launcher/Classicus.m src/launcher/Setup.m src/launcher/PowerPC.m src/compat104.m -framework Cocoa -framework Carbon -framework Security 2>&1 | quiet
lipo -create -output "$A/Contents/MacOS/Classicus" build/intel/i386 build/intel/ppc; rm build/intel/i386 build/intel/ppc
X="$R/Install Rosetta.app/Contents"; mkdir -p "$X/MacOS" "$X/Resources"; sed "s,@VERSION@,$V,g" src/rosetta/Info.plist > "$X/Info.plist"; printf 'APPL????' > "$X/PkgInfo"; cp src/launcher/Classicus.icns "$X/Resources/"
$PPC -O2 -std=gnu99 -o "$X/MacOS/Install Rosetta" src/rosetta/InstallRosetta.m -framework Cocoa -framework Carbon 2>&1 | quiet
gcc-4.0 -arch i386 $S4 -O2 -o "$R/gzfeed" installer/gzfeed.c -lz
cp installer/classicus-tiger installer/classicus-os9 installer/machopatch.py $I/tbepatch.py $I/classicus-intel $I/classicus-paper "src/paper/Classicus Paper.ppd" src/launcher/Classicus.icns "$R/"
{ cat installer/shim.conf | sed '/CLASSICUS_LOG=/d'; echo CLASSICUS_NO_ALTIVEC=1; } > "$R/shim.conf"
cp -R "installer/Tiger Export Kit" "$R/"; chmod 755 "$R/gzfeed" "$R/engine" "$R/classicus-paper" "$R/Tiger Export Kit/"*.command
sed "s,@VERSION@,$V,g" src/launcher/Info.plist > "$A/Contents/Info.plist"
printf 'APPLClsc' > "$A/Contents/PkgInfo"
strip -x "$R/libclassicus_ui.dylib" "$R/rhost.dylib" "$R/libclassicus_tbeshim.dylib"; find "$A" -name .DS_Store -exec rm {} \;
echo "built $A"
