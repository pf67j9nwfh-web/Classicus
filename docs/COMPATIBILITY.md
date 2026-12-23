# Classicus compatibility

Tested with Mac OS X 10.5.8 and Mac OS 9.2.2, on a PowerBook G4 and an iMac G5.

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
| Clipboard (Classic ↔ Mac OS X) | Works | Text both ways. |
| Classic networking | Works | DNS queries from Classic and their replies (SharedIP.kext from Tiger). |
| Printing | Works | SimpleText and Graphing Calculator through LaserWriter 8 to the simulated printer Classicus Paper: several pages, page range, landscape, copies, colour graphics, outline fonts. Not tried on a paper printer. Copies are lost on printers without PostScript. |
| Carbon-only Mac OS X applications | Work | A Carbon test application opened SimpleText in Classic. |
| Installer and uninstaller | Work | Clean install, install over an older version, uninstall (system files identical to the originals afterwards). |
| Sound | Works | Sound output. Sound input needs a default input device in Mac OS X. |
| AppleScript to Mac OS 9 applications | Same as 10.4 | Events to a running Mac OS 9 application are relayed by its Dock proxy; SimpleText's answers match 10.4's exactly (it supports little scripting). `osascript` scripts also start a Mac OS 9 application that isn't running. |
| Classic pane, Memory/Versions tab | Works | Real data from Mac OS 9 (application memory, Mac OS / Classic Support / Classic Enabler / Classic versions). |
| Window appearance | Same as 10.4 | No drop shadows on Classic windows or the Mac OS 9 menu bar. |
| Start at login | Works | Also after a restart of the Mac. |
| Login items | Work | A Mac OS 9 application as a login item, and a Carbon-only login item that opens a Mac OS 9 application. |
| Hide, Hide Others, Show All | Work | From Mac OS 9's application menu, the Dock and scripts; per application, as on 10.4. |
| Force Quit window | Works | Ends only that Mac OS 9 application. As on 10.4, this can take Classic down in rare cases. |
| Exposé, Dashboard | Same as 10.4 | Classic windows fade out in Exposé (F9) and move aside for Show Desktop. |
| Spaces (new in 10.5) | Works | Classic windows stay in their space, the Mac OS 9 menu bar is in all of them, a Dock click goes to the application's space. |
| Changing resolution or colours | Works | 1024x768 and back; thousands and 256 colours, also when an application switches by itself. |
| My Disney Kitchen (Disney Interactive) | Works | Installs, runs full screen in thousands of colours, reacts to clicks, and leaves the desktop as it was when it quits. Its Electronic Registration (256 colours) looks the same as on 10.4. |
| Mac OS 9 Finder (UseRealFinder) | Works | Beside Classic Support. Tested: folder windows, menus, double-click, opening applications, icons, Dock icon, the Classic pane's checkbox, Restart, Shut Down. On 10.4 the setting gives error 41. Its Dock icon and Classicus open a window. Emptying the Trash, Sleep and copying files with it are not tested. |
| Long and Unicode file names | Work | Open and save keep the full name; Mac OS 9 shows a shortened one. |
| Restart / log out with Mac OS 9 applications open | Works | They quit first; unsaved documents bring up their Save dialog. |
| Classic pane, Advanced tab | Works | Extensions off, Rebuild Desktop, Classic sleep, Use the Mac OS 9 Finder. |
| Disks mounted while Classic runs | Works | Appear in Mac OS 9 and leave it when ejected. |
| Several displays | Works | Two displays: windows on either and across both, menus, moving the second display while Classic runs, a full-screen game in thousands of colours on one, 256 colours on the second only. |
| Classicus Setup | Works | Tiger from .iso, .cdr, a compressed .dmg, a mounted disc and a Tiger Export; Mac OS 9 from the .pkg and the .zip; wrong and damaged discs get a clear message. |
| Mac OS 9 on another disk | Works | On a second partition of the hard disk, also when started at login, and on a disk image (HFS+): chosen in the Classic pane, and found by itself when it is the only one. Applications, control panels and printing from there. An ejected disk image is mounted again; if the disk is really gone, 10.4's own dialog offers the Classic pane. |
| Appearance control panel | Works | Themes change colours and fonts at once in all windows and stay after a restart of Classic; all six tabs, collapsing windows. The desktop picture isn't seen, as Mac OS X's desktop is in front. |
