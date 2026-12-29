# Classicus compatibility

Classicus 1.2, with Mac OS 9.2.2.

| Mac | Mac OS X | |
|---|---|---|
| PowerBook G4, iMac G5 | 10.5.8 | [PowerPC Macs](#powerpc-macs) |
| PowerBook G4 | 10.4.11 | [PowerPC Macs with Tiger](#powerpc-macs-with-tiger) |
| MacBook Pro (Core 2 Duo, 2.6 GHz) | 10.6.8 | [Intel Macs](#intel-macs) |
| MacBook (2007, Core 2 Duo, 2.16 GHz) | 10.5.8 | Classic, SimpleText, Calculator, Stickies, the Mac OS 9 Finder and the RAVE 3D test |
| Mac mini (2006, Core Duo, 1.83 GHz, 2 GB, Intel GMA 950) | 10.6.8 | [The first Intel Macs](#the-first-intel-macs-core-solo-and-core-duo) |
| Virtual Intel Macs | 10.4.11 and 10.5.8 | [Intel Macs](#intel-macs), shorter tests |

## PowerPC Macs

| Software | Result | Notes |
|---|---|---|
| Mac OS 9 boot, Classic Support (Finder stand-in) | Works | 12-15 s to start (about 50 s from power-on when started at login). |
| SimpleText | Works | Typing, editing, menus, dialogs, open/save, Read Me documents, clipboard both ways. |
| Graphing Calculator | Works | Equations and plots. |
| Sherlock 2 | Works | File-name search. |
| QuickTime Player 5 | Works | Opens Sample Movie. |
| PictureViewer | Works | Opens Sample Image (double-click / Open With). |
| Drive Setup, Disk Copy | Start | Disk Copy shows its licence agreement first. |
| Acrobat Reader 5 | Starts | Stops at its licence agreement. |
| Internet Explorer 5 | Works | Loads plain HTTP pages (tested with frogfind.com). Modern HTTPS sites give "Security failure". |
| Apple menu items | Work | Apple System Profiler, Calculator, Chooser, Key Caps, Scrapbook, Stickies. Menus open by click or by press-and-drag. |
| Control panels | Work | All 19 open. Startup Disk only says it can't be used with Mac OS X. |
| Netscape Communicator, Outlook Express 5 | Start | Not taken past their first-run setup. |
| Drag and drop (Classic ↔ Mac OS X) | Works | Graphs from Graphing Calculator to the Finder (picture clippings), text between SimpleText and TextEdit both ways. |
| Clipboard (Classic ↔ Mac OS X) | Works | Text both ways. Pictures to Mac OS X as PICT, PNG and TIFF: a graph from Graphing Calculator, in its own colours. |
| Classic networking | Works | DNS queries from Classic and their replies (SharedIP.kext from Tiger). |
| Printing | Works | SimpleText and Graphing Calculator through LaserWriter 8 to the simulated printer Classicus Paper: several pages, page range, landscape, copies, colour graphics, outline fonts. Not tried on a paper printer. Copies are lost on printers without PostScript. |
| Carbon-only Mac OS X applications | Work | A Carbon test application opened SimpleText in Classic. |
| Installing and uninstalling | Work | Setup from the disk image and from the Applications folder; first installation, over an older version (also one that came as a package), uninstall (system files identical to the originals afterwards). |
| Sound | Works | Sound output. Sound input needs a default input device in Mac OS X. |
| AppleScript to Mac OS 9 applications | Same as 10.4 | Events to a running Mac OS 9 application are relayed by its Dock proxy; SimpleText's answers match 10.4's exactly (it supports little scripting). `osascript` scripts also start a Mac OS 9 application that isn't running. |
| Classic pane, Memory/Versions tab | Works | Real data from Mac OS 9 (application memory, Mac OS / Classic Support / Classic Enabler / Classic versions). |
| Window appearance | Same as 10.4 | No drop shadows on Classic windows or the Mac OS 9 menu bar. |
| Dragging and resizing windows | Same as 10.4 | The outline shows over the whole screen, also over Mac OS X's windows and the desktop. |
| Start at login | Works | Also after a restart of the Mac. |
| Login items | Work | A Mac OS 9 application as a login item, and a Carbon-only login item that opens a Mac OS 9 application. |
| Hide, Hide Others, Show All | Work | From Mac OS 9's application menu, the Dock and scripts; per application, as on 10.4. |
| Force Quit window | Works | Ends only that Mac OS 9 application. 3D programs too, 28 times in a row, also full screen, where 10.4 hangs after a few; the resolution goes back. Also when another application is in front, where 10.4 hangs. An application that is just transferring something over the network can take Mac OS 9's Finder or all of Classic with it, as on 10.4. |
| Exposé, Dashboard | Same as 10.4 | Classic windows fade out in Exposé (F9) and move aside for Show Desktop. |
| Spaces (new in 10.5) | Works | Classic windows stay in their space, the Mac OS 9 menu bar is in all of them, a Dock click goes to the application's space. |
| Changing resolution or colours | Works | 1024x768 and back; thousands, 256, 16 and 4 colours, black and white, also when an application switches by itself. |
| Always Open Documents With | Works | A Mac OS 9 application as the default application for a kind of document. |
| My Disney Kitchen (Disney Interactive) | Works | Installs, runs full screen in thousands of colours, reacts to clicks, and leaves the desktop as it was when it quits. Its Electronic Registration (256 colours) looks the same as on 10.4. |
| Mac OS 9 Finder (UseRealFinder) | Works | Beside Classic Support. Tested: folder windows, menus, double-click, opening applications, icons, Dock icon, the Classic pane's checkbox, Restart, Shut Down. On 10.4 the setting gives error 41. Its Dock icon and Classicus open a window. Emptying the Trash and Sleep are not tested. |
| Long and Unicode file names | Work | Open and save keep the full name; Mac OS 9 shows a shortened one. |
| Restart / log out with Mac OS 9 applications open | Works | They quit first; unsaved documents bring up their Save dialog. |
| AppleScript in Mac OS 9 | Works | `tell application "Finder"` from Script Editor, as on 10.4. With the Mac OS 9 Finder on, scripts reach that one: folders, windows, new folders, comments, deleting. |
| Classic pane, Advanced tab | Works | Extensions off, Rebuild Desktop, Classic sleep, Use the Mac OS 9 Finder. |
| Disks mounted while Classic runs | Works | Appear in Mac OS 9 and leave it when ejected. |
| 3D acceleration | Works | OpenGL (AGL) and QuickDraw 3D RAVE on the graphics card, in a window and full screen at 640 × 480, with small test programs: about 2100 frames per second on a Radeon 9700, as on 10.4. The game Nanosaur plays full screen. |
| Several displays | Works | Two displays: windows on either and across both, menus, moving the second display while Classic runs, a full-screen game in thousands of colours on one, 256 colours on the second only. |
| Classicus Setup | Works | Tiger from the DVD (.iso, .cdr, a compressed .dmg, a mounted disc), from .iso images of the four CDs, from a disk with the Classic of a Mac with 10.4.11, and from a Tiger Export; Mac OS 9 from the .pkg and the .zip; wrong and damaged discs get a clear message. |
| Mac OS 9 on another disk | Works | On a second partition of the hard disk, also when started at login, and on a disk image (HFS+): chosen in the Classic pane, and found by itself when it is the only one. Applications, control panels and printing from there. An ejected disk image is mounted again; if the disk is really gone, 10.4's own dialog offers the Classic pane. |
| Appearance control panel | Works | Themes change colours and fonts at once in all windows and stay after a restart of Classic; all six tabs, collapsing windows. The desktop picture isn't seen, as Mac OS X's desktop is in front. |

## PowerPC Macs with Tiger

Apple's Classic does the work here, so this list has only what Classicus adds or touches.

| What | Result | Notes |
|---|---|---|
| Installing and uninstalling | Work | From the disk image and from the Applications folder. They ask you to stop Classic first. After uninstalling, the system files are identical to the originals. |
| Mac OS 9 Finder | Works | Starts with Classic, opens a window when chosen in the application menu; menus, folder windows, Restart, Shut Down (only Classic ends). |
| Colors in Mac OS 9 | Works | Millions to black and white from the Classic pane, also many changes in quick succession. |
| Programs that switch by themselves | Work | Glypha III (256 colours) and Glypha II (16 colours): Mac OS X keeps its millions of colours. Without Classicus the whole screen drops to 256 colours and stays there. |
| 3D, full screen | Works | Nanosaur at 640 × 480. Force Quit ends only the game and puts the resolution back. |
| Clipboard, menus, dragging windows, dialogs | Work | Text both ways between SimpleText and TextEdit. |
| Printing on Classicus Paper | Works | From SimpleText; several copies. Added and removed with `classicus-setup`; the box in the Classic pane runs the same command. |
| Processor use while Classic waits | About 5% | PowerBook G4, 1.67 GHz. |

## Intel Macs

Everything here was tried on the MacBook Pro with 10.6.8, on two displays. The last table says what was tried again with 10.4.11 and 10.5.8.

| Software | Result | Notes |
|---|---|---|
| Classicus Setup | Works | Tiger from a mounted disc or its .iso, Mac OS 9 from the .pkg, the printer Classicus Paper; removing everything again. From the disk image, Setup puts Classicus into the Applications folder and replaces an older one. |
| Installing Rosetta from Setup | Works | On a Mac mini without Rosetta: Setup noticed, Mac OS X offered to install it, got it from Apple (in December 2026), and Setup went on by itself. |
| Mac OS 9 boot | Works | 25-35 s, with the 10.4 startup window; its question about updating the System Folder, the warning before starting, and Extensions Manager in the window. |
| Start at login | Works | On 10.4.11 with real restarts: the disk image with Mac OS 9 opens by itself, then Classic starts. With only the Classic menu on, the image opens and Classic doesn't start. On 10.6.8 tested by starting Classicus's login agent again. |
| SimpleText | Works | Typing, menus, clipboard both ways, printing. |
| Pictures on the clipboard | Work | A graph from Graphing Calculator arrives as PICT, PNG and TIFF with the right colours, in Intel and in PowerPC programs, on all three systems. |
| Graphing Calculator | Works | The demo with its plots. |
| QuickTime Player 5 | Works | Sample Movie; an AIFF file comes out sample for sample. |
| My Disney Kitchen | Works | Full screen, intro movie, typing the name, clicking around the kitchen, sound. As a G3 and as a G4. |
| Internet Explorer 5 | Works | Plain HTTP pages, as on Leopard. Web links in Mac OS 9 applications open in the Mac OS X browser. |
| Double-click in the Finder, the Dock, `open -a Classicus` | Works | Applications, and documents by the application that made them. |
| Opening Mac OS 9 items from other Mac OS X applications | Works | Cocoa and Launch Services calls, from 64-bit, 32-bit and PowerPC applications. |
| Classic pane and menu | Work | All tabs: start, stop, restart, extensions off, startup keys, sleep, Rebuild Desktop, processor, printer, memory. |
| Classic sleep | Works | Wakes up when something is opened. |
| Printing | Works | LaserWriter 8 to Classicus Paper. A picture from PictureViewer also went to a colour inkjet on the network (Epson ET-7750) without an error; Mac OS X needs a driver for the printer. |
| Mac OS 9 Finder | Works | Folder windows, icons, opening applications, new folder, renaming, duplicating files and folders (identical afterwards), moving to the Trash. Emptying the Trash is not tested. |
| Drag and drop (Classic ↔ Mac OS X) | Works | Text and pictures both ways between applications, and clippings to and from the desktop: Graphing Calculator's graphs, text from SimpleText and TextEdit. |
| Colours | Works | Millions, thousands, 256, 16, 4 colours and black and white, for each display; also on displays that offer only millions, as those of virtual Macs do. |
| Always Open Documents With | Works | A Mac OS 9 application as the default application for a kind of document. |
| Mac OS 9 on the startup disk | Works | Also in a folder inside another folder, and on a disk image. |
| AppleScript in Mac OS 9 | Works | Script Editor, also `tell application "Finder"`, with the Mac OS 9 Finder on or off. |
| Disks mounted while Classic runs | Works | Appear in Mac OS 9 and leave it when ejected. |
| Dock icons for Mac OS 9 applications, Stop | Work | |
| Larger disk image for Mac OS 9 | Works | From 4 to 8 and 16 GB on 10.4.11 and 10.6.8, and on 10.5.8 by a copy: every file was the same afterwards. |
| 3D acceleration | Works | OpenGL (AGL) and QuickDraw 3D RAVE on the graphics card, in a window, across two displays and full screen at 640 × 480, with small test programs: 180 to 630 frames per second on a GeForce 8600M GT. The game Nanosaur plays full screen, see below. |
| Force Quit | Works, with a risk | Ends only that Mac OS 9 application; the resolution goes back. After about one in ten in a stress test, Mac OS 9 opened no other application any more; Classicus then offers to restart Classic. Also when another application is in front, where 10.4 hangs. An application that is just transferring something over the network can take Mac OS 9's Finder or all of Classic with it, as on 10.4. |
| Several displays | Works | Two displays: windows on either and across both, dragging from one to the other with the outline on both. |

| | 10.4.11 | 10.5.8 |
|---|---|---|
| Setup | Works: removed and installed again, from the disc image and the package | Works, with Mac OS 9 directly on the startup disk |
| Starting, SimpleText, menus, clipboard, Dock icons, opening from the Finder | Work | Work |
| Classic pane and menu | Work | Work |
| Colours | Work | Work, also switched a hundred times quickly |
| Drag and drop both ways, clippings | Work | Work |
| Mac OS 9 applications in the Finder without the crossed circle; one Dock icon for each, none for Classic itself | Works | Works |
| Printing on Classicus Paper | Works | Works |
| Network (Internet Explorer 5) | Works | Works |

### The first Intel Macs (Core Solo and Core Duo)

These processors have no 64-bit mode, so Mac OS 9 runs in a second engine there, which is new in 1.2. Tried on the Mac mini with 10.6.8 (Core Duo). The virtual Macs
with 10.4.11 and 10.5.8 ran the same engine for a short test: Classic started and SimpleText opened there. No Mac with a Core Solo was at hand.

| | |
|---|---|
| Setup, with Rosetta from Apple, a Tiger DVD image and a Mac OS 9 package | Works, about three minutes |
| Mac OS 9 boot, and SimpleText open | Works, 37-39 s together |
| SimpleText, Graphing Calculator (3D graph), Internet Explorer 5 | Work |
| Opening from the Finder, Dock icons, quitting all applications | Work |
| 3D acceleration | Works: OpenGL 187 frames per second drawn point by point and 567 from a list, RAVE 521; full screen at 640 × 480 351 and 473 |
| Processor time with SimpleText open and nothing to do | about 4 % of one core for Mac OS 9 and 3 % for Classic |

A program that writes to certain wrong addresses can stop Classic there, where otherwise only the program would end: a 32-bit process has to share its
address space with Mac OS 9.

## Full-screen 3D

**GL Full** from the disk image's Extras, 640 × 480 (800 × 600 on the virtual Macs, whose displays have nothing smaller), in frames per second. The screen has its own resolution again afterwards.
Before 1.2, OpenGL programs that don't ask for a certain refresh rate couldn't go full screen on displays that tell theirs, as most external ones do: Apple's Classic didn't find a mode for them.

| Mac | Drawn point by point | From a list |
|---|---|---|
| PowerBook G4, 10.5.8, Radeon 9700 | 651 | 1993 |
| PowerBook G4, 10.4.11, Radeon 9700, external display | 2107 | 2448 |
| MacBook Pro, 10.6.8, GeForce 8600M GT | 306 | 1129 |
| Mac mini, 10.6.8, GMA 950, external display | 351 | 473 |
| Virtual Macs, 10.4.11 and 10.5.8 | 22 and 12 | 20 and 14 |

## Tests on all four systems

On the PowerBook G4 with 10.5.8, the MacBook Pro with 10.6.8 and the virtual Intel Macs with 10.4.11 and 10.5.8:

| Test | Result |
|---|---|
| Open every application in Mac OS 9's Applications folder and elsewhere on its disk, one after another | All open: 49 to 52 each. A few say what they need, such as speech recognition, or have nothing to do. |
| Start and stop Classic, at once, in between, several times in a row, with documents to open, with force | 16 to 24 variations each, no failure |
| Clipboard both ways, documents, disk images, hide and show, number of colours, the Mac OS 9 Finder, 3D | Work |
| Tiger on CDs | On the PowerBook G4 with 10.5.8, with images of the four CDs: Disc 1 alone (English), Disc 1 and Disc 2 together, and Disc 2 added later for a Japanese Mac OS 9. The files are the same as from the DVD. |
| Languages | Classic starts with Mac OS 9's language set to each of the 49 numbers for languages and regions on the PowerBook, and to four on the virtual Mac with Tiger. That was an English Mac OS 9 that was told to be another. |
| Original Mac OS 9.2.2 in 16 versions, from Apple's disc "Mac OS 9 Install Disc" | US and International English, German, French, Spanish, Italian, Dutch, Swedish, Danish, Norwegian, Finnish, Brazilian Portuguese, Japanese, Korean, Simplified and Traditional Chinese, each on a disk image on the PowerBook G4 with 10.5.8: Classic puts its files in, starts, and SimpleText opens with its menus in that language. Nothing more was tried with most of them. |
| Setup with that disc | As an .iso and as a mounted disc: Setup lists the 16 versions, with the one in the language of Mac OS X chosen (tried with English and Japanese). French installed from it and started: on the virtual Mac with 10.5.8 as a second disk image, and on the PowerBook G4 with 10.5.8 beside the English System Folder. |
| An original Japanese Mac OS 9.2.2, everything Apple's CD installs | On the PowerBook G4 with 10.5.8: works. Installing it from its CD with Classic, Classic's own Japanese files, the Finder, Kotoeri, SimpleText, Graphing Calculator, documents, Japanese text through the clipboard both ways, printing. On the one with 10.4.11 and the virtual Mac with 10.5.8: starting, typing and printing work. The installer stopped at a help disk image that Classic can't open; Mac OS 9 was complete by then. In a later attempt on the PowerBook with 10.5.8, the installer from the CD stopped because it couldn't find its own files. |
| Mac OS 9 in two languages on one Mac | On the PowerBook G4 with 10.5.8: an English Mac OS 9, and a copy of it that was told to be Japanese on another disk. Classic gives each its own files, and starts with the one that is chosen in System Preferences > Classic, back and forth. |

## Extensions and control panels

About 115 extensions, 130 control panels, 100 Control Strip modules and some contextual menu plug-ins from the System 7 and Mac OS 8/9 years, added to Mac OS 9.2.2 on the virtual Intel Macs: the extensions one at a time, the control panels in groups of six and each opened, the Control Strip modules in larger groups. The question was whether Classic starts and stays up with them; what each one does was not tried in detail. The ones that crashed were compared with Classic on 10.4 on a PowerBook.

| Software | Result | Notes |
|---|---|---|
| Nearly all of them | Start | Among them Kaleidoscope 2.3.1, Default Folder 3.1.5, FinderPop 1.9.2, SmoothType 2.1.1, Snapz Pro 2.0.1, Type Reunion Deluxe 2.6. |
| CD Sunrise 2.2.0 | Crashes at startup | A CD driver for the hardware. Same on 10.4 (error 10). |
| ColorSwitch Pro 1.2.0 | Crashes at startup | Same on 10.4 (error 10). |
| Extension List 2.0.1 | Crashes at startup | Same on 10.4 (bus error). |
| Cohiba 1.0.0 | Waits at startup | Shows a window of its own; click Continue Bootup. Some shareware also shows its notice or a question there: open the startup window with the triangle to see it. |
| CloseView, Easy Access, Extensions Strip Control | Start | The control panel didn't open a window. |
| Glidel | Needs the Mac OS 9 Finder | |

If Classic no longer starts after adding something, turn on "Turn Off Extensions" in the Advanced tab of the Classic pane, start Classic, and take the item out of the System Folder.

## Older applications

Shareware and commercial programs from 1987 to 2021, tried on a PowerBook G4 with 10.5.8 and a MacBook Pro with 10.6.8. When something went wrong, it was compared with Classic on 10.4.

| Software | Made for | Result | Notes |
|---|---|---|---|
| The Fool's Errand | 68k, black and white | Works | Its menus open while the mouse button is held, as they always did. |
| 3 in Three, At the Carnival | 68k, 256 colours or fewer | Work | Set Mac OS 9 to 256 colours first; Mac OS X keeps its own colours. Opening the puzzle file opens it in its application. |
| Glider+ 3.1.2, Glypha 3.0 | 68k, black and white | Work | Played. The menu bar can stay dark when Glypha comes forward, as on 10.4. |
| Glypha II 1.1 | 68k, 16 colours | Works | Set Mac OS 9 to 16 colours first, in Classicus's window or the Classic menu. (On 10.4 it can't run: Classic has no 16 colours there.) |
| Glypha III 1.0.2 | 256 colours | Works | Switches to 256 colours by itself. |
| Stella Obscura 1.1 | 68000, black and white | Starts | Its 3D pictures need a viewer made of paper. |
| Flappy Mac 1.1 | Any Mac | Works | No other Mac OS 9 application can start while it is in front, as on 10.4. |
| Marathon 1.2, Marathon 2 | 68k and PowerPC, 256 colours | Work | Full screen. Marathon 2 played, Marathon only up to its main menu. |
| NIH Image 1.63 | PowerPC | Works | On a 1920 × 1200 display it says that it lacks memory: give it more in the Mac OS 9 Finder's Get Info window. Its own unpacking program fails with error -43, as on 10.4; StuffIt Expander unpacks it. |
| Fetch 2.1 | 68k, FTP | Works | Lists and downloads (files compared). It can only let the server call back, which most servers refuse when the Mac is behind a router. |
| StuffIt Expander 6 | PowerPC | Works | Unpacked all of these, up to 27 MB. |
| Corel WordPerfect 3.5e | 68k and PowerPC | Works | Tried on the MacBook Pro: installed, typed, formatted, saved, and opened its documents from the Finder. |
| Nanosaur demo | PowerPC, QuickDraw 3D | Works | Played on both, with the graphics card and full screen. On the MacBook Pro, with a second display connected, a game ended with "Cannot Get map image!" until it had more memory (Get Info in the Mac OS 9 Finder, 24 MB). Quit it with its own Quit command: on the PowerBook Force Quit ends it cleanly, on the MacBook Pro it can stay half ended or take Classic with it (then use Force Classic to Quit). |
