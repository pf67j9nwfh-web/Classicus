/* The few Cocoa methods of Mac OS X 10.5 that Classicus uses, for 10.4. Each is added only where it is missing, so 10.5 and 10.6 keep their own.
   (Mac OS X 10.4's Objective-C runtime; 32-bit only, as 10.4's Cocoa is.) */
#if !__LP64__
#import <Cocoa/Cocoa.h>
#include <objc/objc-class.h>
#include <objc/objc-runtime.h>
static id fm_contents(NSFileManager *s, SEL c, NSString *p, NSError **e) { return [s directoryContentsAtPath:p]; }
static id fm_attributes(NSFileManager *s, SEL c, NSString *p, NSError **e) { return [s fileAttributesAtPath:p traverseLink:NO]; }
static BOOL fm_remove(NSFileManager *s, SEL c, NSString *p, NSError **e) { return [s removeFileAtPath:p handler:nil]; }
static BOOL fm_copy(NSFileManager *s, SEL c, NSString *a, NSString *b, NSError **e) { return [s copyPath:a toPath:b handler:nil]; }
static BOOL fm_set(NSFileManager *s, SEL c, NSDictionary *a, NSString *p, NSError **e) { return [s changeFileAttributes:a atPath:p]; }
static BOOL fm_make(NSFileManager *s, SEL c, NSString *p, BOOL all, NSDictionary *a, NSError **e)
{
    BOOL dir = NO; if ([s fileExistsAtPath:p isDirectory:&dir]) return all && dir;
    if (all && [p length] > 1 && ![s fileExistsAtPath:[p stringByDeletingLastPathComponent]] && !fm_make(s, c, [p stringByDeletingLastPathComponent], YES, a, e)) return NO;
    return [s createDirectoryAtPath:p attributes:a];
}
static id st_replace(NSString *s, SEL c, NSString *a, NSString *b) { return [[s componentsSeparatedByString:a] componentsJoinedByString:b]; }
static id st_split(NSString *s, SEL c, NSCharacterSet *w)
{
    NSMutableArray *r = [NSMutableArray array]; unsigned i, from = 0, n = [s length];
    for (i = 0; i < n; i++) if ([w characterIsMember:[s characterAtIndex:i]]) { [r addObject:[s substringWithRange:NSMakeRange(from, i - from)]]; from = i + 1; }
    [r addObject:[s substringFromIndex:from]]; return r;
}
static id cs_newline(id s, SEL c) { return [NSCharacterSet characterSetWithCharactersInString:@"\n\r"]; }
static id bp_rounded(id s, SEL c, NSRect r, float x, float y)
{
    NSBezierPath *p = [NSBezierPath bezierPath]; float m = MIN(MIN(x, y), MIN(r.size.width, r.size.height) / 2); NSRect i = NSInsetRect(r, m, m);
    [p appendBezierPathWithArcWithCenter:NSMakePoint(NSMinX(i), NSMinY(i)) radius:m startAngle:180 endAngle:270];
    [p appendBezierPathWithArcWithCenter:NSMakePoint(NSMaxX(i), NSMinY(i)) radius:m startAngle:270 endAngle:360];
    [p appendBezierPathWithArcWithCenter:NSMakePoint(NSMaxX(i), NSMaxY(i)) radius:m startAngle:0 endAngle:90];
    [p appendBezierPathWithArcWithCenter:NSMakePoint(NSMinX(i), NSMaxY(i)) radius:m startAngle:90 endAngle:180];
    [p closePath]; return p;
}
static void add(Class c, SEL s, char *types, void *f)
{
    struct objc_method_list *l; if (class_getInstanceMethod(c, s)) return;
    l = calloc(1, sizeof *l); l->method_count = 1; l->method_list[0].method_name = s; l->method_list[0].method_types = types; l->method_list[0].method_imp = (IMP)f; class_addMethods(c, l);
}
@interface ClassicusCompat : NSObject @end
@implementation ClassicusCompat
+ (void)load
{
    Class f = [NSFileManager class], s = [NSString class]; if (floor(NSAppKitVersionNumber) >= 949 /* 10.5 */) return;
    add(f, @selector(contentsOfDirectoryAtPath:error:), "@16@0:4@8^@12", fm_contents); add(f, @selector(attributesOfItemAtPath:error:), "@16@0:4@8^@12", fm_attributes);
    add(f, @selector(removeItemAtPath:error:), "c16@0:4@8^@12", fm_remove); add(f, @selector(copyItemAtPath:toPath:error:), "c20@0:4@8@12^@16", fm_copy);
    add(f, @selector(setAttributes:ofItemAtPath:error:), "c20@0:4@8@12^@16", fm_set); add(f, @selector(createDirectoryAtPath:withIntermediateDirectories:attributes:error:), "c24@0:4@8c12@16^@20", fm_make);
    add(s, @selector(stringByReplacingOccurrencesOfString:withString:), "@16@0:4@8@12", st_replace); add(s, @selector(componentsSeparatedByCharactersInSet:), "@12@0:4@8", st_split);
    add([NSCharacterSet class]->isa, @selector(newlineCharacterSet), "@8@0:4", cs_newline);
    add([NSBezierPath class]->isa, @selector(bezierPathWithRoundedRect:xRadius:yRadius:), "@32@0:4{_NSRect={_NSPoint=ff}{_NSSize=ff}}8f24f28", bp_rounded);
}
@end
#endif
