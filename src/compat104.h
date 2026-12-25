/* So that the same sources build with the 10.4u SDK (one Intel and one PowerPC program for Mac OS X 10.4 to 10.6) */
#ifndef CLASSICUS_COMPAT104
#define CLASSICUS_COMPAT104
#include <AvailabilityMacros.h>
#if MAC_OS_X_VERSION_MAX_ALLOWED < 1050
typedef long SRefCon;
#ifdef __OBJC__
#ifndef NSINTEGER_DEFINED
typedef int NSInteger; typedef unsigned NSUInteger; typedef float CGFloat;
#endif
/* found by name while running: 10.4 doesn't have it */
@interface NSObject (ClassicusGradient)
- (id)initWithStartingColor:(NSColor *)a endingColor:(NSColor *)b;
- (void)drawInRect:(NSRect)r angle:(float)a;
- (void)drawInBezierPath:(NSBezierPath *)p angle:(float)a;
@end
#endif
#endif
#ifndef _CS_DARWIN_USER_TEMP_DIR
#define _CS_DARWIN_USER_TEMP_DIR 65537
#endif
#endif
