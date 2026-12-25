#import <Cocoa/Cocoa.h>
#include <Carbon/Carbon.h>
#include "../compat104.h"
@class SetupBackground, SetupCard;
@interface SetupPage : NSView { } @end
@interface SetupController : NSObject {
    NSWindow *window; SetupBackground *back; NSView *page; SetupCard *zone; NSButton *nextButton, *backButton; NSProgressIndicator *bar; NSTextField *phase;
    int cur, stopTicks; CFAbsoluteTime doneAt; BOOL busy, finished, wantPaper, wantDisk; NSButton *paperBox; NSPopUpButton *popup;
    NSString *tigerPath, *tigerKind, *tigerName, *tigerIcon, *os9Path, *os9Kind, *failure;
    NSMutableArray *images; NSMutableString *log, *partial; NSFileHandle *out;
}
+ (SetupController *)shared;
- (void)show;
- (BOOL)isOpen;  - (BOOL)mayQuit;
- (void)go:(int)n; - (void)pageWelcome; - (void)pageTiger; - (void)pageMacOS9; - (void)pageInstall; - (void)pageDone;
- (void)tigerState; - (void)os9State; - (void)choose:(NSString *)p; - (void)examine:(NSString *)p image:(NSString *)img; - (void)keep; - (void)scan;
- (void)takeTiger:(NSString *)p kind:(NSString *)k name:(NSString *)n icon:(NSString *)i; - (void)takeMacOS9:(NSString *)k;
- (BOOL)good:(NSString *)k; - (void)os9Button; - (void)os9:(NSString *)k shown:(NSString *)shown; - (void)install; - (void)finish:(BOOL)start; - (void)cleanUp;
@end
BOOL ClassicInstalled(void);   /* Apple's Classic, patched by Classicus, is there */
BOOL MacOS9Installed(void);    /* a System Folder that Classic can use, on any disk */
NSArray *SystemFolders(void);
NSString *FolderOfType(NSString *folder, OSType t, NSString *english);     /* a folder in a System Folder, by its name there */
NSString *ClassicLacksLanguage(void);    /* the language of Mac OS 9, if Classic's files for it aren't installed, although Tiger has them */
void UseSystemFolder(NSString *p); void ChooseSystemFolderIfNone(void);
BOOL ClassicRunning(void);
#ifdef CLASSICUS_INTEL
NSString *Support(void);       /* ~/Library/Application Support/Classicus */
void MountMacOS9(void);
void ForgetClassicDomain(void);
#endif
