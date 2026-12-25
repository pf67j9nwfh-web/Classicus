CLASSICUS @VERSION@
The Classic environment on Mac OS X 10.5 Leopard (PowerPC), and more for Classic on 10.4 Tiger (PowerPC)


ON MAC OS X 10.4 TIGER

Tiger has Classic. Classicus adds to it, in System Preferences > Classic > Advanced:
- "Use the Mac OS 9 Finder": the Finder of your System Folder, with its windows and menus. Choose it in Mac OS 9's application menu and a window opens.
- "Colors in Mac OS 9": millions, thousands, 256, 16, 4 or black and white, for old programs that want few colors. Mac OS X keeps its own. A program that switches by itself no longer changes the colors of the whole screen, either.
- "Printer that makes PDF files": a printer called Classicus Paper, for Mac OS 9 and Mac OS X. It needs an administrator's password. Restart Classic afterwards.
- Menus flicker less, and a full-screen game that is forced to quit gives the screen back.
The installer changes TruBlueEnvironment (in Classic Startup.app) and the Classic pane, keeps the originals beside them, and adds /Library/Classicus. "Uninstall Classicus" puts the originals back.
If the picture of Classic's windows is ever wrong, this command in Terminal gives the drawing back to Tiger; colors are then as they were, and the Mac OS 9 Finder stays:
defaults -currentHost write com.apple.Classic ClassicusColors -bool NO
The rest of this text is about Mac OS X 10.5.


WHAT YOU NEED

Classicus contains no Apple software. After the installation Classicus Setup opens and helps you to add it:

1. Mac OS X 10.4 Tiger for PowerPC, any version from 10.4 to 10.4.11. One of these:
- the Tiger install DVD
- a disc image of it (.iso, .cdr, .dmg or .toast)
- a disk that has Tiger on it, or a Mac with Tiger in target disk mode
- a PowerPC Mac that runs Tiger: copy the Tiger Export Kit to it, and bring back the file it makes
Discs that came with Intel Macs don't have Classic.

2. Mac OS 9.1 or later (9.2.2 is best). If a disk of this Mac has a System Folder, Setup finds it, on any disk and with any name, and there is nothing to do. You can also skip this step. Otherwise, one of these:
- a Mac OS 9 installer package (.pkg), also zipped, in a tar archive or on a disc image. The name and language don't matter.
- a disk, folder or archive with a System Folder
Setup can also show a web page that keeps such packages.

If your installer is called "Classicus with Apple files", Tiger's part is already in it. That version is for your own Macs only; please don't pass it on.


USING IT

- Double-click a Mac OS 9 application or document and Classic starts by itself.
- System Preferences > Classic has the settings: start at login, startup options, sleep, memory. It can also show the Classic menu in the menu bar.
- Mac OS 9 applications print to the printers you set up in Mac OS X. After you add a printer, restart Classic.
- No printer? Setup can add "Classicus Paper", which makes PDF files instead. They open in Preview and are kept in /Users/Shared/Classicus Paper.
- To see Setup again, open Classicus while Classic is running and click Setup.


WHAT IT CHANGES

- Apple's Classic files are put back where Tiger had them, in /System/Library.
- The Finder, the Dock, SystemUIServer, loginwindow, /usr/bin/open and /usr/bin/osascript load a small library that hands Mac OS 9 items to Classic. The originals are kept next to them, with names that end in ".classicus-orig".
- An input manager in /Library/InputManagers does the same for other applications.
- /Library/Classicus and /Applications/Classicus.app are added, and the printer Classicus Paper if you choose it.
If a Mac OS X update replaces one of these files, install Classicus again.


REMOVING IT

Stop Classic, then open "Uninstall Classicus". It puts everything back, and leaves your Mac OS 9 System Folder, applications and PDF files alone.


IF SOMETHING GOES WRONG

Installer log: /var/log/classicus_install.log
Classic's log: /tmp/classicus_tbe.log
In Terminal, "sh /Library/Classicus/bin/classicus-setup status" shows what is installed.
If the Finder ever misbehaves, "sudo touch /Library/Classicus/ls.off" switches the Finder and Dock changes off; log out and in afterwards.
