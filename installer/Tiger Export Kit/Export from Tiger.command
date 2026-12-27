#!/bin/sh
# Export from Tiger.command - part of Classicus. Double-click it on a PowerPC Mac that runs Mac OS X 10.4 Tiger (any version).
# Makes "Classicus Tiger Export.cpgz" on its Desktop, for Classicus Setup on the Mac with Mac OS X 10.5 Leopard.
PATH=/usr/bin:/bin:/usr/sbin:/sbin; export PATH
O="$HOME/Desktop/Classicus Tiger Export.cpgz"; S=/System/Library
clear
echo "Classicus - Tiger Export"
echo "========================"
echo "This copies this Mac's Classic environment into \"Classicus Tiger Export.cpgz\" on your Desktop."
echo "Nothing on this Mac is changed."
echo
end() { echo; echo "$*"; echo; echo "You can close this window now."; exit; }
case "`sw_vers -productVersion`" in 10.4|10.4.*) ;; *) end "Sorry, this Mac runs Mac OS X `sw_vers -productVersion`. The export needs Mac OS X 10.4 Tiger." ;; esac
[ "`uname -p`" = powerpc ] || end "Sorry, this is an Intel Mac. Tiger for Intel Macs doesn't have Classic."
t="$S/CoreServices/Classic Startup.app/Contents/Resources/TruBlueEnvironment"; [ -e "$t.orig" ] && t="$t.orig"
[ "`md5 -q "$t" 2>/dev/null`" = 65ddf692585f939b174c7df0f1251e86 ] || end "Sorry, this Mac's Classic is missing or isn't the version Classicus knows."
T=`mktemp -d /tmp/classicustiger.XXXXXX` || end "Sorry, there is no room for temporary files."
for i in "$S/CoreServices/Classic Startup.app" "$S/Extensions/SharedIP.kext" "$S/PreferencePanes/Classic.prefPane" "$S/CoreServices/Menu Extras/Classic.menu"; do
  b=`basename "$i"`; echo "  $b"
  ditto --rsrc "$i" "$T/$b" || { rm -rf "$T"; end "Sorry, $b couldn't be copied."; }
done
r="$T/Classic Startup.app/Contents/Resources"; [ -e "$r/TruBlueEnvironment.orig" ] && mv -f "$r/TruBlueEnvironment.orig" "$r/TruBlueEnvironment"; rm -f "$r/TBETrace"
p="$T/Classic.prefPane/Contents/MacOS/Classic"; [ -e "$p.classicus-orig" ] && mv -f "$p.classicus-orig" "$p"     # if Classicus is on this Mac
ditto -c -z --rsrc "$T" "$O" || { rm -rf "$T"; end "Sorry, the export couldn't be written to the Desktop."; }
rm -rf "$T"
end "Done. Copy \"Classicus Tiger Export.cpgz\" from the Desktop to the Mac with Leopard and choose it in Classicus Setup."
