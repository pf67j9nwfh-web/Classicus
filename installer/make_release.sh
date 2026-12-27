#!/bin/sh
# Build build/Classicus <version>.dmg, for PowerPC and Intel Macs, on Mac OS X 10.6 (see src/intel/build.sh for what that needs).
# First run installer/make_powerpc.sh on a PowerPC Mac with 10.5 and copy its build/PowerPC.tgz to build here.
set -e
cd "`dirname "$0"`/.."; V=`cat installer/VERSION`; A=build/intel/Classicus.app
[ -f build/PowerPC.tgz ] || { echo "build/PowerPC.tgz is missing: run installer/make_powerpc.sh on a PowerPC Mac" >&2; exit 1; }
[ "$1" = --no-build ] || sh src/intel/build.sh
W=`mktemp -d /tmp/clrel.XXXXXX`; trap 'rm -rf "$W"' 0; mkdir "$W/ppc" "$W/dmg"
tar xzf build/PowerPC.tgz -C "$W/ppc"
grep -q "^$V " "$W/ppc/Classicus/version" || { echo "build/PowerPC.tgz is another version" >&2; exit 1; }
cp -Rp $A "$W/dmg/"; mkdir "$W/dmg/Classicus.app/Contents/Resources/PowerPC"; mv "$W/ppc/Classicus" "$W/dmg/Classicus.app/Contents/Resources/PowerPC/"
ln -s /Applications "$W/dmg/Applications"; sed "s/@VERSION@/$V/" installer/ReadMe.txt > "$W/dmg/Read Me.txt"; cp LICENSE "$W/dmg/License.txt"
mkdir "$W/dmg/Extras"; mv "$W/ppc/Uninstall Classicus.app" "$W/dmg/Extras/Uninstall Classicus (PowerPC).app"
cp -Rp "$A/Contents/Resources/Install Rosetta.app" "$W/dmg/Extras/"; cp -R "installer/Tiger Export Kit" "$W/dmg/Extras/"; chmod 755 "$W/dmg/Extras/Tiger Export Kit/"*.command
T="$W/dmg/Extras/3D Tests (Mac OS 9)"; mkdir "$T"; M=src/intel/tests/os9     # Mac OS 9 applications, made here
python $M/mkos9.py $M/gl3d.c "$T/GL 3D" Cl3d; python $M/mkos9.py $M/gl3d.c "$T/GL Full" Cl3f -DFULL=1; python $M/mkos9.py $M/rave.c "$T/RAVE" ClRV
find "$W/dmg" -name .DS_Store -exec rm {} \;; chmod -R u=rwX,go=rX "$W/dmg/Extras"
D="build/Classicus $V.dmg"; rm -f "$D"     # makehybrid, since "hdiutil create -srcfolder" opens the image for a while, and a running Classic puts its folders on every disk
hdiutil makehybrid -quiet -hfs -hfs-volume-name Classicus -o "$W/image.dmg" "$W/dmg"; hdiutil convert -quiet "$W/image.dmg" -format UDZO -o "$D"
ls -l "$D"
