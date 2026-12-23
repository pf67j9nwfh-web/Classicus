#!/bin/sh
# Build Classicus.app (PowerPC, Mac OS X 10.5)
set -e
cd "$(dirname "$0")"
OUT=${1:-../../build/Classicus.app}
rm -rf "$OUT"; mkdir -p "$OUT/Contents/MacOS" "$OUT/Contents/Resources"
gcc -arch ppc -O2 -Wall -std=gnu99 -mmacosx-version-min=10.5 -o "$OUT/Contents/MacOS/Classicus" Classicus.m Setup.m -framework Cocoa -framework Carbon -framework Security
gcc -arch ppc -O2 -Wall -std=gnu99 -mmacosx-version-min=10.5 -o "$OUT/Contents/Resources/ClassicDockProxy" ../dockproxy/ClassicDockProxy.m -framework Cocoa -framework Carbon
cp Info.plist "$OUT/Contents/"
printf 'APPLClsc' > "$OUT/Contents/PkgInfo"
cp Classicus.icns "$OUT/Contents/Resources/"
echo "built $OUT"
