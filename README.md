<p align="center">
  <img src="docs/images/classicus-icon.png" width="128" height="128" alt="Classicus icon">
</p>

<h1 align="center">Classicus</h1>

<p align="center">
  <a href="#install">Installation</a> ·
  <a href="#use">Using It</a> ·
  <a href="#how-it-works">How It Works</a> ·
  <a href="docs/COMPATIBILITY.md">Compatibility</a> ·
  <a href="#known-issues">Known Issues</a>
</p>

<p align="center">
  <img src="docs/images/screenshot-leopard.png" alt="Graphing Calculator, SimpleText and the Mac OS 9 Finder running on Mac OS X Leopard">
  <br><sub>Graphing Calculator, SimpleText and the Mac OS 9 Finder on Mac OS X 10.5.8, on an iMac G5.</sub>
</p>

---

Classicus brings over and patches the Classic Environment from Mac OS X Tiger to Mac OS X Leopard on PowerPC Macs.
It extracts the direct pieces of Classic Environment (TruBlueEnvironment) from and patches them to be able to run
on Mac OS X Leopard directly in the same exact integrated manner as you had on Tiger.  This fixes one of my biggest
gripes with running PowerPC Macs on Leopard where you had to choose a trade off in whether or not you wanted the more
modern (relatively speaking) environment and features of Leopard, or you stick to Tiger if you wanted to still be able
to run your older Classic applications from Mac OS 9 and before. Wish I could've had this back in the day but better
late than never.

Please note that there still may be functionality gaps at this time, but so far every bug that has been found has been
able to be fixed.

## How it works

| Piece | What it does |
|---|---|
| `TruBlueEnvironment` (TBE) | Tiger's TBE, re-linked (DYNAMIC_LOOKUP + LC_LOAD_DYLIB) so it loads the shim. Installed setuid root in Classic Startup.app; the original is kept as `TruBlueEnvironment.orig`. |
| `libclassicus_tbeshim.dylib` | The shim. It rebinds TBE's imports and patches its BAL host-callback table to fix what 10.5 changed: process notifications, event delivery, Classic window flushing (shadow framebuffer + its own flush), window tags, child windows, CGBlt, the IOFramebuffer fill accelerator (refused, so Mac OS 9 fills in software), clipboard promises, document opening, the screen's colour depth (256 and thousands of colours are kept inside Classic; the Mac's display stays in millions). It also blocks any Apple Event from Classic that would shut down, restart or log out the Mac. |
| `/Library/Classicus/shim.conf` | Shim settings (`CLASSICUS_*=value`). `CLASSICUS_DEBUG_COMMANDS=1` allows the developer commands in the control FIFO. |
| `Classicus.app` | Runs in the background with no Dock icon, like Classic on 10.4 (`defaults write net.classicus.Classicus ShowDockIcon -bool YES` gives it one). Starts and stops Classic, lists the open Mac OS 9 applications, opens Mac OS 9 applications and documents (drop, Open With, the "Open in Classic" service, its Dock menu if the Dock icon is on). Its window appears only when you open Classicus while Classic is running. |
| `Classic Startup.tiger` | Apple's own Classic Startup, patched to load the UI shim, which starts TruBlueEnvironment for it. Shows the 10.4 startup window with the Mac OS 9 startup screen, and quits when Classic is up. |
| Classicus input manager | In `/Library/InputManagers`. Loads the LaunchServices hook into every Cocoa application, so they can open Mac OS 9 items too. Carbon-only applications get it from the Finder, Dock, `open` or whatever launches them (loginwindow for login items). |
| `libclassicus_ui.dylib` + Classic.prefPane + Classic.menu | Tiger's Classic preference pane and menu extra, patched to load the UI shim, which answers their Classic process and start/stop calls from Classicus. |
| ClassicDockProxy | One small proxy app per running Mac OS 9 application, so each has its own Dock icon (with its Mac OS 9 icon), Cmd-Tab entry, Hide, Quit and Force Quit. |
| `libclassicus_ls.dylib` (LaunchServices hook) | Loaded into patched Finder, Dock, SystemUIServer, loginwindow, `/usr/bin/open` and `/usr/bin/osascript`. When 10.5 refuses to open an item with "Classic is no longer supported" (kLSNoClassicEnvironmentErr, -10828), it hands the item to Classicus instead, so double-clicking a Mac OS 9 application (or choosing one in Open With) opens it in Classic, starting Classic first if needed, as on 10.4. Everything else passes through untouched. It also leaves 10.5's "unsupported" badge (the crossed circle) off Mac OS 9 applications' icons; `touch /Library/Classicus/badge.keep` brings it back. |
| Classicus Setup | Part of `Classicus.app` (`Setup.m`). Runs `classicus-tiger`, which recognises Tiger discs, disks and exports and takes Classic out of them, and `classicus-setup guided`. |
| Classicus Paper | A CUPS backend and a PPD: a colour PostScript printer whose sheets are PDF pages. |
| Classic Startup stub | Takes the place of Classic Startup's executable and opens Classicus.app (login item, old aliases). |
| `SharedIP.kext` | Tiger's kext, copied to `/System/Library/Extensions`; gives Classic networking. |

## Requirements

- A PowerPC Mac with Mac OS X 10.5 (tested on a PowerBook G4 and an iMac G5 with 10.5.8).
- Mac OS X 10.4 Tiger for PowerPC, any version: the install DVD, a disc image of it, a disk with Tiger, or a Mac that runs
  Tiger. Classicus takes `Classic Startup.app`, `SharedIP.kext`, `Classic.prefPane` and `Classic.menu` from it. These are the
  same files in 10.4.0 and 10.4.11. Discs that came with Intel Macs don't have them.
- Mac OS 9.1 or later (tested with 9.2.2): a System Folder on any disk, or an installer package or archive with one.

## Install

Open `Classicus 1.0.dmg` and then **Classicus.pkg**. Classicus Setup opens at the end and does the rest:

1. **Tiger**: drop a Tiger DVD, a disc image (`.iso`, `.cdr`, `.dmg`, `.toast`) or a disk with Tiger on the window, or just insert
   the disc. For a Mac that runs Tiger there is the **Tiger Export Kit** (a button in Setup, and a folder on the disk image):
   copy it there, open *Export from Tiger*, and drop the file it makes on the window.
2. **Mac OS 9** (optional): Setup looks for System Folders of 9.1 or later on all disks, whatever they are called. If there is one,
   just continue; if there are several, choose. Otherwise drop a Mac OS 9 installer package (`.pkg`, `.mpkg`), a zip or tar archive
   or disc image with one, or a disk, folder or archive with a System Folder. Setup goes by what is inside, not by the name, so any
   language or variant will do. A button opens a page of the Macintosh Repository that keeps such packages. **Skip** is fine too.
3. **Install**: about a minute and a half from a DVD image. **Classicus Paper**, a printer that makes PDF files, is optional.

To see Setup again, open Classicus while Classic runs and click **Setup…**.

**Uninstall Classicus** on the same disk image puts everything back. In Terminal:

```sh
sh /Library/Classicus/bin/classicus-setup status
sudo sh /Library/Classicus/bin/classicus-setup install      # again, e.g. after an update replaced the Finder
sudo sh /Library/Classicus/bin/classicus-setup uninstall
sudo sh /Library/Classicus/bin/classicus-setup paper on     # or off: the printer Classicus Paper
```

`sudo touch /Library/Classicus/ls.off` switches the Finder/Dock/application hook off without uninstalling.

## Build

On Mac OS X 10.5 with Xcode 3 and the 10.4u SDK:

```sh
installer/make_installer.sh                                            # build/Classicus 1.0.dmg
installer/make_installer.sh --with-apple "Classicus Tiger Export.cpgz"  # build/Classicus with Apple files 1.0.dmg
```

The second one has Tiger's part inside, for installing on several of your own Macs. It contains Apple's software, so don't pass it on.

## Use

- Double-click a Mac OS 9 application in the Finder (or open it from the Dock, Spotlight or `open`): it opens in
  Classic, starting Classic first if needed. Documents whose creator is a Mac OS 9 application open in Classic when
  no Mac OS X application claims them; otherwise use Open With > the Mac OS 9 application.
- To start Classic, open **Classicus.app**, use System Preferences > Classic or the Classic menu extra, or open any
  Mac OS 9 application or document with Classicus. Each running Mac OS 9 application gets its own Dock icon.
- **Use the Mac OS 9 Finder** (System Preferences > Classic > Advanced) runs the System Folder's own Finder beside Classic
  Support, with its windows and menus, now and each time Classic starts. It is Apple's hidden setting, `defaults -currentHost
  write com.apple.Classic UseRealFinder -bool YES`, which by itself only gives error 41, on 10.4 too. Its Restart and Shut
  Down restart or stop Classic, never the Mac. Its desktop icons stay behind Mac OS X's desktop. To open
  a window, click the Mac OS 9 Finder in the Dock (it opens the disk with Mac OS 9 if no window is open), or use **Open Mac OS 9
  Finder Window** in its Dock menu or in Classicus's window, which also starts Classic if necessary and offers to turn the setting on if it is off. With the
  keyboard: Command-Shift-Up Arrow, type the disk's name, Command-O.
- The triangle in the startup window shows or hides the Mac OS 9 startup screen; Classic remembers the choice.
- Logging out, restarting or shutting down quits the open Mac OS 9 applications first (they may ask to save), then Classic.
- Mac OS 9 applications print to the Mac OS X printers: LaserWriter 8 lists them in the Print dialog, with the default one chosen (or the
  last one used, or the first). Restart Classic after adding a printer. **Classicus Paper** needs no printer: each job becomes a
  PDF in `/Users/Shared/Classicus Paper` and opens in Preview.
- Several displays: Classic windows can be on any of them, and each has its own colours in the Monitors control panel.
- **Stop** quits each Mac OS 9 application (they may ask to save) and then ends Classic. **Force Classic to Quit** ends it at once.
- Log: `/tmp/classicus_tbe.log` (set by `CLASSICUS_LOG`).

## Known issues

- Internet Explorer 5 loads plain HTTP pages only: modern HTTPS needs newer encryption than it has.
- Applications that are already open when Classicus is installed need to be reopened before they can open Mac OS 9 items.
- Printers that don't understand PostScript (most inkjets) print one copy, whatever number of copies was entered in the Mac OS 9
  Print dialog: LaserWriter 8 leaves copying to the printer.
- Turning off or quitting the Mac OS 9 Finder while one of its alerts is open can stop Classic. Answer the alert first.
- Force-quitting a Mac OS 9 application in its first few seconds can leave Classic unable to open others; restart Classic then.

See [docs/COMPATIBILITY.md](docs/COMPATIBILITY.md) for tested software.
