#!/bin/sh
# Build the installer for PowerPC Macs, on Mac OS X 10.5 (Developer Tools needed; uses sudo for file ownership).
#   make_installer.sh [--with-apple <Apple.cpgz>]
# Without the option: build/PowerPC.tgz, with the package and the uninstaller, for make_release.sh. They contain no Apple files.
# With it: a disk image with Apple's files (from "Classicus Tiger Export.cpgz") inside, for your own PowerPC Macs, in one step.
set -e
cd "`dirname "$0"`/.."; C=`pwd`; V=`cat installer/VERSION`; I=$C/installer
APPLE=; NAME=Classicus
if [ "$1" = "--with-apple" ]; then APPLE=$2; NAME="Classicus with Apple files"; [ -f "$APPLE" ] || { echo "no $APPLE" >&2; exit 1; }; fi
W=`mktemp -d /tmp/clpkg.XXXXXX`; trap 'sudo rm -rf "$W"' 0
echo "== building $V"
tools/build_shim.sh; tools/build_ui.sh; tools/build_ls.sh
sh src/launcher/build.sh "$W/Classicus.app"
sed -i '' "s,<string>@VERSION@</string>,<string>$V</string>," "$W/Classicus.app/Contents/Info.plist"
gcc -arch ppc -O2 -Wall -mmacosx-version-min=10.5 -o src/startupstub/ClassicStartupStub src/startupstub/ClassicStartupStub.c -framework ApplicationServices

echo "== staging"
R=$W/root; L=$R/Library/Classicus; B=$L/share/InputManager/Classicus.bundle/Contents
mkdir -p $L/bin $B/MacOS
cp src/tbeshim/libclassicus_tbeshim.dylib src/uishim/libclassicus_ui.dylib src/uishim/libclassicus_pane.dylib src/lsshim/libclassicus_ls.dylib $L/
cp installer/classicus-setup installer/classicus-tiger installer/classicus-os9 installer/asroot.py installer/machopatch.py installer/forget_classic.py $L/bin/
gcc -arch ppc -O2 -Wall -mmacosx-version-min=10.5 -o $L/bin/gzfeed installer/gzfeed.c -lz
mkdir -p "$L/Export Kits"; cp -R "installer/Tiger Export Kit" "$L/Export Kits/"; chmod 755 "$L/Export Kits/Tiger Export Kit/"*.command
chmod 755 $L/bin/*
cp src/startupstub/ClassicStartupStub installer/shim.conf $L/share/
mkdir -p $L/share/Paper; cp src/paper/classicus-paper "src/paper/Classicus Paper.ppd" $L/share/Paper/
gcc -arch ppc -O2 -Wall -bundle -mmacosx-version-min=10.5 -o $B/MacOS/Classicus src/inputmanager/ClassicusOpen.m -framework Foundation
cp src/inputmanager/Info $L/share/InputManager/Info; cp src/inputmanager/Info.plist $B/Info.plist
strip -x $L/*.dylib
# archives, so that Installer doesn't look for "moved" copies of the applications to update
ditto -c -z --rsrc --keepParent "$W/Classicus.app" $L/share/Classicus.app.cpgz
[ -n "$APPLE" ] && cp "$APPLE" $L/Apple.cpgz
find $R -name .DS_Store -exec rm {} \;
sudo chown -R root:wheel $R; sudo chown root:admin $R $R/Library; sudo chmod 1775 $R $R/Library; sudo chmod -R u=rwX,go=rX $R/Library/Classicus
KB=`sudo du -sk $R | awk '{print $1}'`; NF=`sudo find $R | wc -l | tr -d ' '`

echo "== package"
P="$W/dmg/$NAME.pkg"; mkdir -p "$P/Contents"; cp -R installer/Resources "$P/Contents/Resources"
chmod 755 "$P/Contents/Resources/InstallationCheck" "$P/Contents/Resources/VolumeCheck" "$P/Contents/Resources/postflight"
sed -i '' "s/@VERSION@/$V/" "$P/Contents/Resources/English.lproj/"*
[ -n "$APPLE" ] && touch "$P/Contents/Resources/includes_apple_files"
(cd $R && sudo pax -w -x cpio . | gzip -9 -c > "$P/Contents/Archive.pax.gz")
sudo mkbom $R "$P/Contents/Archive.bom"; sudo chown `id -un` "$P/Contents/Archive.bom"
printf 'pmkrpkg1' > "$P/Contents/PkgInfo"
cat > "$P/Contents/Info.plist" <<END
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>CFBundleIdentifier</key><string>net.classicus.pkg</string>
<key>CFBundleName</key><string>Classicus</string>
<key>CFBundleShortVersionString</key><string>$V</string>
<key>IFMajorVersion</key><integer>${V%%.*}</integer>
<key>IFMinorVersion</key><integer>`echo $V | cut -d. -f2`</integer>
<key>IFPkgFlagAllowBackRev</key><true/>
<key>IFPkgFlagAuthorizationAction</key><string>RootAuthorization</string>
<key>IFPkgFlagDefaultLocation</key><string>/</string>
<key>IFPkgFlagFollowLinks</key><true/>
<key>IFPkgFlagInstallFat</key><false/>
<key>IFPkgFlagInstalledSize</key><integer>$KB</integer>
<key>IFPkgFlagIsRequired</key><false/>
<key>IFPkgFlagOverwritePermissions</key><false/>
<key>IFPkgFlagRelocatable</key><false/>
<key>IFPkgFlagRestartAction</key><string>NoRestart</string>
<key>IFPkgFlagRootVolumeOnly</key><true/>
<key>IFPkgFlagUpdateInstalledLanguages</key><false/>
<key>IFPkgFormatVersion</key><real>0.10000000149011612</real>
</dict></plist>
END

osacompile -o "$W/dmg/Uninstall Classicus.app" "installer/Uninstall Classicus.applescript"
mkdir -p build
if [ -z "$APPLE" ]; then rm -f build/PowerPC.tgz; (cd "$W/dmg" && COPYFILE_DISABLE=1 tar czf "$C/build/PowerPC.tgz" .); ls -la build/PowerPC.tgz; exit 0; fi
echo "== disk image"
sed "s/@VERSION@/$V/" installer/Resources/English.lproj/ReadMe.txt > "$W/dmg/Read Me.txt"
cp LICENSE "$W/dmg/License.txt"
D="build/$NAME $V.dmg"; rm -f "$D"
hdiutil create -quiet -volname "$NAME" -srcfolder "$W/dmg" -fs HFS+ -format UDZO "$D"
ls -la "$D"
