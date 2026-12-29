Classicus @VERSION@
=============

Runs Mac OS 9 applications under Mac OS X using Classic Environment on Mac OS X Tiger through Mac OS X Snow Leopard for Intel and
PowerPC.

- PowerPC Macs with Mac OS X 10.5 Leopard. With 10.4 Tiger, which has Classic, it adds additional functionality (see below)
- Intel Macs with Mac OS X 10.4 Tiger, 10.5 Leopard or 10.6 Snow Leopard, also the first ones with a Core Solo or
  Core Duo processor

Classicus contains no Apple software. You need
- Mac OS X 10.4 Tiger for PowerPC Macs: its installation DVD or CDs (or disc images of them), another partition or disk with
  Mac OS X Tiger installed on it, or another PowerPC Mac that already runs Mac OS X Tiger to export its files from (see Tiger Export Kit
  in Extras). Intel versions of Mac OS X Tiger will not contain these files.
- Mac OS 9.1 or later, in any language: an installer package, a disc (or its image) with one or several, or a System Folder. If it isn't in English, use the Mac OS X
  Tiger installation DVD, or both Disc 1 and Disc 2 of the CDs (in any language). Disc 2 contains the Classic files for non-English
  languages. A disk with Mac OS X Tiger installed on it only has the languages that were already installed there.
- on Snow Leopard also Rosetta. If it isn't installed yet, Setup has Mac OS X ask for it. Install Rosetta in Extras does the same.
  Tiger and Leopard have it.

Install
1. Open Classicus right here, or drag it to the Applications folder and open it there. Both do the same: opened here, Setup puts Classicus
   into the Applications folder itself.
2. Setup asks for Tiger and for Mac OS 9.
   - Intel Macs: it needs no administrator, everything goes to the Library folder in your home folder. Mac OS 9 gets a disk image of its
     own there, or goes directly on the startup disk, as you like.
   - PowerPC Macs with Leopard: it asks for an administrator's password, as Classic is a part of the system.

Update from Classicus 1.0 or 1.1
Open Classicus right here and click Install. It replaces the older one. Mac OS 9, your settings and the files from Tiger stay.
If your Mac OS 9 isn't in English and 1.0 couldn't start it, open Setup afterwards and choose a Tiger DVD, or Disc 2 of the CDs: 1.0 took
only the languages of your Mac OS X.

PowerPC Macs with Tiger
Classic and Mac OS 9 have to be there already. Classicus only asks whether to add itself to Classic, and for an administrator's password.
It changes two files of Classic and keeps the originals. In System Preferences > Classic > Advanced there is then "Use the Mac OS 9 Finder", "Colors in Mac OS 9" and "Printer that makes PDF files" (Classicus Paper, which
asks for an administrator's password). Everything else stays Apple's.

The first start asks to update files in the Mac OS 9 System Folder: click Update.

Use
- Double-click a Mac OS 9 application or document, and Classic starts by itself. Each application gets its own icon in the Dock.
- System Preferences > Classic has the settings: start at login, the Classic menu, sleep, the Mac OS 9 Finder, and more.
- "Classicus Paper" is a printer that makes PDF files. Add it in Setup, or in the Classic pane on Intel Macs and on PowerPC
  Macs with Tiger.
- Open Classicus while Classic is running to stop it, to choose the number of colours that Mac OS 9 sees, to always open a kind of
  document with a Mac OS 9 application, to give the disk image with Mac OS 9 more room (Intel), or to come back to Setup.

3D Tests
Three small Mac OS 9 applications in Extras show whether 3D uses the graphics card. Start Classic, then double-click one:
- GL 3D: a turning ring in OpenGL. Its window's title has the name of the graphics card and the frames per second.
- GL Full: the same full screen at 640 x 480 (800 x 600 on virtual Macs) for about half a minute; the frame rates come in a window afterwards.
- RAVE: a turning shape in QuickDraw 3D RAVE.
They have no menus: the close box or Command-Q quits.

Remove
- Intel: open Classicus while Classic is running, click Setup and then Remove Classicus. This moves the parts in your Library folder, and
  the disk image with Mac OS 9 and everything on it, to the Trash: copy what you want to keep first. Then put Classicus in the Trash.
  A Mac OS 9 that is directly on the startup disk stays there.
- PowerPC: stop Classic, then open Uninstall Classicus in Extras. Mac OS 9 and your files stay where they are.

If something goes wrong
If Classic doesn't react any more, open Classicus and press Stop, and then Stop again to force it.
The log is Library/Logs/Classicus.log in your home folder on an Intel Mac, and /tmp/classicus_tbe.log on a PowerPC Mac.
On a PowerPC Mac, /var/log/classicus_install.log is the log of the installation, and in Terminal
"sh /Library/Classicus/bin/classicus-setup status" shows what is installed.
