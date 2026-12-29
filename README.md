<p align="center">
  <img src="docs/images/classicus-icon.png" width="128" height="128" alt="Classicus icon">
</p>

<h1 align="center">Classicus</h1>

<p align="center">
  <a href="#install">Installation</a> ·
  <a href="#use">Using It</a> ·
  <a href="#intel-macs">Intel Macs</a> ·
  <a href="#how-it-works">How It Works</a> ·
  <a href="docs/COMPATIBILITY.md">Compatibility</a> ·
  <a href="#known-issues">Known Issues</a> ·
  <a href="#license">License</a>
</p>

<p align="center">
  <img src="docs/images/screenshot-leopard.png" alt="Graphing Calculator, SimpleText and the Mac OS 9 Finder running on Mac OS X Leopard">
  <br><sub>Graphing Calculator, SimpleText and the Mac OS 9 Finder on Mac OS X 10.5.8, on an iMac G5.</sub>
</p>

<table align="center">
  <tr>
    <td align="center"><a href="docs/images/screenshot-tiger-intel.png"><img src="docs/images/screenshot-tiger-intel.png" width="290" alt="Mac OS 9.2.2 with an OpenGL test and SimpleText on Mac OS X 10.4.11 with an Intel processor"></a><br><sub>10.4.11 Tiger, Intel (virtual Mac)</sub></td>
    <td align="center"><a href="docs/images/screenshot-leopard-intel.png"><img src="docs/images/screenshot-leopard-intel.png" width="290" alt="Mac OS 9.2.2 with a RAVE 3D test, Calculator, Stickies and SimpleText on Mac OS X 10.5.8 on a MacBook"></a><br><sub>10.5.8 Leopard, white MacBook (2007)</sub></td>
    <td align="center"><a href="docs/images/screenshot-snow-leopard.png"><img src="docs/images/screenshot-snow-leopard.png" width="290" alt="Mac OS 9.2.2 with Graphing Calculator, SimpleText and Internet Explorer 5 on Mac OS X 10.6.8 on a MacBook Pro"></a><br><sub>10.6.8 Snow Leopard, MacBook Pro</sub></td>
  </tr>
</table>
<p align="center"><sub>Classic on Intel Macs. The coloured discs are GL 3D and RAVE, the 3D tests from the disk image's Extras folder.</sub></p>

---

Classicus ports over and patches the Classic Environment from Mac OS X Tiger on to Intel and PowerPC Macs running Mac OS X Tiger through Mac OS X Snow Leopard:

| Mac | Mac OS X |
|---|---|
| PowerPC (G4, G5) | 10.5 Leopard |
| PowerPC | 10.4 Tiger, which has Classic: Classicus [adds to it](#powerpc-macs-with-tiger) |
| Intel, 32-bit (Core Solo, Core Duo) and 64-bit (Core 2 Duo, Xeon or later) | 10.4 Tiger, 10.5 Leopard, 10.6 Snow Leopard |

Classicus also adds enhancements for PowerPC Macs running Mac OS X Tiger.  The download package contains support for all five target OS platforms.

It extracts the direct pieces of Classic Environment (TruBlueEnvironment) from and patches them to be able to run
directly in the same exact integrated manner as on Tiger.  This fixes one of my biggest
gripes with running PowerPC Macs on Leopard where you had to choose a trade off in whether or not you wanted the more
modern (relatively speaking) environment and features of Leopard, or you stick to Tiger if you wanted to still be able
to run your older Classic applications from Mac OS 9 and before. Wish I could've had this back in the day but better
late than never.

On Intel Macs Mac OS 9 gets an emulated PowerPC processor via a JIT translator: see [Intel Macs](#intel-macs).

Please note that there still may be functionality gaps at this time.

## How it works

| Piece | What it does |
|---|---|
| `TruBlueEnvironment` (TBE) | Tiger's TBE, re-linked (DYNAMIC_LOOKUP + LC_LOAD_DYLIB) so it loads the shim. Installed setuid root in Classic Startup.app; the original is kept as `TruBlueEnvironment.orig`. |
| `libclassicus_tbeshim.dylib` | The shim. It rebinds TBE's imports and patches its BAL host-callback table to fix what 10.5 changed: process notifications, event delivery, Classic window flushing (shadow framebuffer + its own flush), window tags, child windows, CGBlt, the IOFramebuffer fill accelerator (refused, so Mac OS 9 fills in software), clipboard promises, document opening, the outline of a window while it is dragged or resized (Mac OS 9 draws it on the screen itself, outside its windows; a transparent window shows it), the screen's colour depth (black and white, 4, 16, 256 and thousands of colours are kept inside Classic; the Mac's display stays in millions). It also blocks any Apple Event from Classic that would shut down, restart or log out the Mac. |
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

### PowerPC Macs with Tiger

Classicus adds the additional functionality found in its ports to PowerPC Macs running Mac OS X Tiger.

 In System Preferences > Classic > Advanced:
- **Use the Mac OS 9 Finder**: the Finder of the System Folder runs beside Classic Support, with its windows and menus. Choose *Finder* in Mac OS 9's
  application menu, and a window opens. (Apple's hidden preference `UseRealFinder` alone gives error 41.)
- **Colors in Mac OS 9**: millions, thousands, 256, 16, 4 or black and white. Only Mac OS 9 sees the change, also when a program switches by itself: Mac OS X
  keeps its colours. Tiger's Classic has nothing below 256 colours.
- **Printer that makes PDF files**: adds Classicus Paper (see [Use](#use)). It asks for an administrator's password. Restart Classic afterwards.
- Less flicker in Mac OS 9's menus, less work for the processor while Classic waits, and a full-screen program that is forced to quit gives the screen back.

Classicus patches `TruBlueEnvironment` and `Classic.prefPane` to load the shim, keeps the originals beside them, and adds `/Library/Classicus`. The shim hooks a
short list of calls there (`CL_TIGER_HOOKS` in `tbeshim.c`); the Dock, the Finder, opening, printing to your other printers and the network stay Apple's. **Uninstall Classicus** puts the
originals back. `defaults -currentHost write com.apple.Classic ClassicusColors -bool NO` gives the drawing of Classic's windows back to Tiger, without the choice of colours.

## Requirements

- One of the Macs in the table above. Tested: a PowerBook G4 and an iMac G5 with 10.5.8, a PowerBook G4 with 10.4.11, a MacBook Pro (Core 2 Duo) with 10.6.8, a white
  MacBook of 2007 (Core 2 Duo) with 10.5.8, a Mac mini of 2006 (Core Duo, 1.83 GHz) with 10.6.8, and virtual Intel Macs with 10.4.11 and 10.5.8.
  A Core Solo hasn't been tried: it has the same instructions as the Core Duo, but only one processor core for Mac OS 9 and Mac OS X together.
- On Snow Leopard also Rosetta. If it isn't installed yet, Setup opens a small PowerPC application, and Mac OS X asks whether to install Rosetta. The same application, **Install Rosetta**, is in Extras on the disk image. Rosetta is also an optional install of the Snow Leopard disc. Tiger and Leopard have it by default.
- Mac OS X 10.4 Tiger for PowerPC, any version: the install DVD or CDs, disc images of them, another partition or disk with Tiger, or a Mac that runs
  Tiger. Classicus takes `Classic Startup.app`, `SharedIP.kext`, `Classic.prefPane` and `Classic.menu` from it. These are the
  same files in 10.4.0 and 10.4.11. Discs that came with Intel Macs don't have them.
- Mac OS 9.1 or later (tested with 9.2.2): a System Folder on any disk, or an installer package or archive with one.
  It may be in any language. Classic puts files of its own in the System Folder, and Tiger has them in 15: English, French, German, Italian, Spanish, Dutch,
  Swedish, Danish, Norwegian, Finnish, Portuguese, Japanese, Korean, Simplified and Traditional Chinese. Setup takes all of them from a Tiger DVD, whatever
  language the disc is in. In the set of four CDs, Disc 1 has Classic in English and Disc 2 has the other languages: use both. A Mac OS 9 in another language, such as Polish or Russian, which Apple's Classic refuses, starts with the English files.
  If Classic says that it can't start with a Mac OS 9 in your language yet, open Setup and choose a Tiger DVD, or Disc 2 of the CDs: a disk with Tiger, or an export
  from it, has only the languages that were installed there. Tested with an original Mac OS 9.2.2 in each of the 15 languages, on Leopard on a PowerBook G4: Classic starts, and SimpleText opens.
  With the Japanese one also its Finder, typing with Kotoeri, the clipboard and printing. Classicus's own windows are in English. Several copies of Mac OS 9 in different languages can be on one Mac, each in a System Folder of its own (on an Intel Mac also each on a disk image of its own: `Mac OS 9`, `Mac OS 9 2` and so on). Choose the one to use in System Preferences > Classic; Classic runs one at a time.

## Install

Open `Classicus 1.2.dmg`.

Open **Classicus** right on the disk image, or drag it to Applications and open it there. Both do the same, on Intel and on PowerPC Macs: opened on the
disk image, Classicus Setup puts Classicus into Applications itself.

- **Intel:** no administrator is needed: everything goes to the Library folder of your home folder.
- **PowerPC with Leopard:** Setup asks for an administrator's password when it installs.
- **PowerPC with Tiger:** Classic and Mac OS 9 have to be there already. Classicus just asks whether to add itself to Classic, and for an administrator's password.

Classicus Setup then goes through these steps:

1. **Tiger**: drop a Tiger DVD, a disc image (`.iso`, `.cdr`, `.dmg`, `.toast`) or a disk with Tiger on the window, or just insert
   the disc. A partition or disk of this Mac with Tiger is found by itself; if there are several, choose. From the CDs, Setup needs Disc 1, and Disc 2 too
   if your Mac OS 9 isn't in English: drop both, or with one CD drive install from Disc 1 first, and Setup asks for Disc 2 at the end. For a Mac that runs Tiger there is the **Tiger Export Kit** (a button in Setup, and in Extras on the disk image):
   copy it there, open *Export from Tiger*, and drop the file it makes on the window.
2. **Mac OS 9** (optional): Setup looks for System Folders of 9.1 or later on all disks, whatever they are called. If there is one,
   just continue; if there are several, choose. Otherwise drop a Mac OS 9 installer package (`.pkg`, `.mpkg`), a zip or tar archive
   or disc image with one, or a disk, folder or archive with a System Folder. Setup goes by what is inside, not by the name, so any
   language or variant will do. If there are several, as on Apple's disc with 16 versions, the one in the language of your Mac OS X is chosen;
   pick another from the list if you like. To add a second language later, open Setup again and choose the disc again.
   Setup can open two web pages that have Mac OS 9: the [Internet Archive](https://archive.org/details/macos9installdisc), with that whole disc (3.7 GB),
   and the [Macintosh Repository](http://www.macintoshrepository.org/1262-mac-os-9-2-2-classic-multilingual-dvd-installer-for-panther-and-tiger), with single packages. **Skip** is fine too.
3. **Install**: about two minutes from a DVD image. **Classicus Paper**, a printer that makes PDF files, is optional. On an Intel Mac you also
   choose where Mac OS 9 goes: see [Where Mac OS 9 can be](#where-mac-os-9-can-be).

The first start asks to update files in the System Folder: click Update.

**Updating from 1.0 or 1.1:** Open Classicus on the new disk image and click **Install**. Mac OS 9, your settings and the files from Tiger stay.
If your Mac OS 9 isn't in English and 1.0 couldn't start it, open Setup afterwards and choose a Tiger DVD, or Disc 2 of the CDs: 1.0 took only the languages of your Mac OS X.

To see Setup again, open Classicus while Classic runs and click **Setup…**.

**Removing it:** on an Intel Mac, click **Setup…** and then **Remove Classicus…**. That puts its parts, the disk image with Mac OS 9 included, in the
Trash (a Mac OS 9 directly on the startup disk stays there). Then put Classicus itself in the Trash. On a PowerPC Mac, **Uninstall Classicus** in Extras
on the disk image puts everything back.

On a PowerPC Mac, in Terminal:

```sh
sh /Library/Classicus/bin/classicus-setup status
sudo sh /Library/Classicus/bin/classicus-setup install      # again, e.g. after an update replaced the Finder
sudo sh /Library/Classicus/bin/classicus-setup uninstall
sudo sh /Library/Classicus/bin/classicus-setup paper on     # or off: the printer Classicus Paper
```

`sudo touch /Library/Classicus/ls.off` switches the Finder/Dock/application hook off without uninstalling.

### Where Mac OS 9 can be

Classic starts any System Folder of 9.1 or later on any disk that Mac OS X can write to (Mac OS Extended), on every one of these Macs: on the startup disk,
on another disk or partition, or on a disk image. Choose it in System Preferences > Classic.

When Setup installs Mac OS 9 on an Intel Mac, you choose between

- **a disk image of its own** (recommended): `Mac OS 9.sparseimage` in `~/Library/Application Support/Classicus`. It opens by itself when Classicus or Classic
  starts, so also after you log in if **Start Classic when you log in** or the Classic menu is on, and when you open a Mac OS 9 item. It grows as needed, and is easy to copy or throw away.
  It has room for 4 GB. To make it larger, open Classicus while Classic runs and click **Mac OS 9 Disk Size…**. Classic stops for that and starts again. A disk image that Classicus
  1.0 or 1.1 made on Leopard is copied to a larger one, and the old one goes to the Trash.
- **directly on the startup disk**: the folders `System Folder` and `Applications (Mac OS 9)`, as on a Mac that came with Mac OS 9. This is offered when
  you may write there and there is no `System Folder` yet.

To move from the disk image to the disk later, stop Classic, copy both folders from the disk image to the startup disk in the Finder, and choose the
new one in System Preferences > Classic.

On a PowerPC Mac, Setup installs Mac OS 9 on the startup disk. If there is a System Folder already, the new one goes beside it, with its applications in a folder of their own
(`System Folder 2` and `Applications (Mac OS 9) 2`, or whatever they are called in that language).

## Build

The disk image is built in two steps, because it has parts for both kinds of Macs:

```sh
installer/make_powerpc.sh       # on a PowerPC Mac with 10.5, Xcode 3 and the 10.4u SDK: build/PowerPC.tgz
installer/make_release.sh       # on an Intel Mac with 10.6, Xcode 3 and its 10.4u and 10.5 SDKs, with PowerPC.tgz in build: build/Classicus 1.2.dmg
```

`src/intel/build.sh` builds just the application, without the parts for PowerPC Macs. `src/intel/tests` has test programs for its processor: `vtest` compares it with results
recorded on a real PowerPC system, `btest` compares the translator with the interpreter on random programs, `smc` does the same with programs that change
while they run, `vectest` compares AltiVec with results from a real G4, and `nettest` tries the network.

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
  keyboard: Command-Shift-Up Arrow, type the disk's name, Command-O. Mac OS 9 scripts that `tell application "Finder"` reach this Finder
  while it is on, and Mac OS X's Finder otherwise.
- The triangle in the startup window shows or hides the Mac OS 9 startup screen; Classic remembers the choice.
- Logging out, restarting or shutting down quits the open Mac OS 9 applications first (they may ask to save), then Classic.
- Mac OS 9 applications print to the Mac OS X printers: LaserWriter 8 lists them in the Print dialog, with the default one chosen (or the
  last one used, or the first). Restart Classic after adding a printer. **Classicus Paper** needs no printer: each job becomes a
  PDF in `/Users/Shared/Classicus Paper` and opens in Preview. Add it in Setup, or on PowerPC Macs with Tiger in System Preferences > Classic > Advanced.
  Mac OS 9's own desktop printers are off in the Mac OS 9 Finder: Mac OS X does the printing.
- Several displays: Classic windows can be on any of them, and each has its own colours in the Monitors control panel.
- **Stop** quits each Mac OS 9 application (they may ask to save) and then ends Classic. If they
  don't quit, press Stop again, or use **Force Classic to Quit**, which ends it at once.
- To always open a kind of document with a Mac OS 9 application, open Classicus while Classic runs and click **Always Open Documents With…** (also in the
  Classic menu). Choose a document of that kind, then the application. Mac OS X's own Get Info window can't choose Mac OS 9 applications any more, but the
  way back is there: Open with, another application, Change All.
- Old games may ask for 256 or 16 colours, or black and white. Many switch by themselves; for the others there is a pop-up menu in Classicus's window,
  **Colors** in the Classic menu, and Mac OS 9's Monitors control panel. Only Mac OS 9 sees it: the rest of the screen keeps its colours.
- If Mac OS 9 doesn't get round to opening something for half a minute, Classicus says so and offers to end Classic. Some old games let no
  other application start while they are in front: quit the game, and the other one opens.
- 3D games are accelerated, as on Tiger: OpenGL and QuickDraw 3D RAVE use the graphics card of the Mac, in a window or full screen.
  **3D Tests** in Extras on the disk image shows the graphics card and the frame rate (source: `src/intel/tests/os9`).
  If you force one to quit, give it a few seconds: Classicus waits until Mac OS 9 can take it, ends the program and puts the
  screen's resolution back. (On Tiger this often hangs Classic.)
- Log: `/tmp/classicus_tbe.log` on PowerPC Macs (set by `CLASSICUS_LOG`), `~/Library/Logs/Classicus.log` on Intel Macs.

## Intel Macs

Classic itself (TruBlueEnvironment) is a PowerPC program, and Rosetta runs it, but Rosetta can't run Mac OS 9 inside it. So Mac OS 9 uses an emulated processor:

| Piece | What it does |
|---|---|
| `engine` | An emulated PowerPC G4 for Mac OS 9. It translates PowerPC code to Intel code as it goes (AltiVec in `vec.c`), with an exact interpreter for the rest (`interp.c`). There are two of them in one file, and Mac OS X takes the one for the processor: a 64-bit one (`jit.c`), and since 1.2 a 32-bit one for the Core Solo and Core Duo (`jit32.c`). It shares the memory of TruBlueEnvironment and does what the PowerPC kernel does for Classic: system calls, traps, exceptions, interrupts, preemptive tasks. |
| Network (`net.c`) | Part of the engine. Tiger's kernel extension for Classic's network is PowerPC only, so this turns Mac OS 9's network traffic into ordinary connections of Mac OS X. |
| `rhost.dylib` | Loaded into TruBlueEnvironment. Hands Mac OS 9 to the engine and makes the calls to Mac OS X that Mac OS 9 asks for; stands in for the PowerPC hardware and kernel functions that aren't there. |
| Desktop database (`desktop.c`) | Part of `rhost.dylib`. 10.6 no longer has the service that knows the icons, comments and applications of a Mac OS 9 disk, so Classicus keeps that itself. |
| `libclassicus_tbeshim.dylib`, `libclassicus_ui.dylib` | The same shims as on PowerPC Macs, with what 10.6 changed and what is different under Rosetta. |
| `tbepatch.py` | Makes a copy of TruBlueEnvironment that loads under Rosetta. |
| Application hook (`finder`) | A scripting addition that the applications of Mac OS X load, the Finder and the Dock among them, and a small agent that asks them to. Opens Mac OS 9 items in Classic instead of saying that Classic is no longer supported. No file of Mac OS X is changed. |
| Classic pane (`pane`) | The Classic pane of System Preferences, rebuilt: System Preferences on Intel can't load Tiger's. |
| `classicus-intel` | What Setup runs. No administrator needed: everything is in the Library folder of your home folder. |

**Use** it as on a PowerPC Mac, with these differences:

- Double-click Mac OS 9 applications, or open them from the Dock, Spotlight or any other Mac OS X application. In Terminal:
  `open -a Classicus` and the item. A document without a file name extension opens in the Mac OS 9 application that made it, if
  there is one; plain text files of SimpleText open in TextEdit.
- If a Mac OS X application crashes twice right after it has loaded Classicus's hook, the hook leaves that one alone from then on: its name is
  in `~/Library/Application Support/Classicus/hook.skip`, where you can also add or remove names, one on each line.
- System Preferences > Classic has the settings, among them the Mac OS 9 Finder, start at login, the Classic menu in the menu bar, sleep, and
  whether Mac OS 9 gets a G4 or a G3. Turn the G4 off if an application has trouble with it.
- Mac OS 9 sees one processor, whatever number the Mac has. The few Mac OS 9 programs that could use two run on one.
- Classic shows the 10.4 startup window, with the Mac OS 9 startup screen in it.
- For **Classicus Paper**, tick it in Setup or in the Advanced tab of the pane. Other printers of Mac OS X work too; restart Classic after adding one.
- The log from the time before is `Classicus (last time).log`.

## Known issues

- Applications that are already open when Classicus is installed need to be reopened before they can open Mac OS 9 items.
- Printers that don't understand PostScript (most inkjets) print one copy, whatever number of copies was entered in the Mac OS 9
  Print dialog: LaserWriter 8 leaves copying to the printer.
- When the Mac OS 9 Finder is turned off while other Mac OS 9 applications are open, it is only hidden, and gone the next time Classic starts: Mac OS 9
  can't end it safely in between. Quitting it from the Dock while one of its alerts is open can stop Classic. Answer the alert first.
- Classic uses some processor time while it is awake: with SimpleText open and nothing to do, about 10 % of one core on a 2.6 GHz
  Core 2 Duo, 7 % on a 1.83 GHz Core Duo and 6 % on a PowerBook G4. Many games keep a whole processor busy all the time, as they did on real Macs. Classic goes
  to sleep when no Mac OS 9 application is open, after the time set in the Classic pane, and then uses next to none.
- Force-quitting a Mac OS 9 application while it transfers something over the network can end the Mac OS 9 Finder or stop Classic, as on
  Tiger. Cancel the transfer first.
- A program that says it is short of memory, or an old 3D game that ends with an odd message, may need more: choose its icon in the Mac OS 9
  Finder, then File > Get Info > Memory. Large and second displays make games need more.
- Force Quit is a last resort in Mac OS 9, on Tiger too: afterwards it sometimes opens no other application any more. In a test of ending programs by force
  over and over, that didn't happen on the PowerBook G4 with Leopard, but after about one in ten on Intel Macs. Classicus then says that Classic isn't responding and offers to restart it.
- Mac OS 9 programs that read the screen, such as magnifiers and colour meters, see only Mac OS 9's own windows.

See [docs/COMPATIBILITY.md](docs/COMPATIBILITY.md) for tested software.

## License

Classicus is under the [MIT License](LICENSE). That covers Classicus itself, not the parts of Mac OS X Tiger and Mac OS 9 that it uses: those
are Apple's, aren't included, and come from your own copies.
