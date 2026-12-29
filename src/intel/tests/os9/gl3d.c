/* A Mac OS 9 application: a lit torus through OpenGL, with the renderer's name and the frame rate in the window's title. It draws
   with one call for each vertex, then from a display list, five seconds each, and changes over again and again.
   With FULL defined it draws full screen, 640 x 480 (800 x 600 where the display has nothing smaller, as virtual Macs), for 26 seconds, and shows the frame rates in a window afterwards.
   See mkos9.py for how it becomes a Mac OS 9 application. */
#include "os9.h"
#ifndef FULL
#define FULL 0
#endif
IMPORTS(
    X("InterfaceLib", "InitGraf") X("InterfaceLib", "InitFonts") X("InterfaceLib", "InitWindows") X("InterfaceLib", "InitMenus") X("InterfaceLib", "InitCursor")
    X("InterfaceLib", "NewCWindow") X("InterfaceLib", "SetPort") X("InterfaceLib", "WaitNextEvent") X("InterfaceLib", "FindWindow") X("InterfaceLib", "DragWindow")
    X("InterfaceLib", "TrackGoAway") X("InterfaceLib", "TickCount") X("InterfaceLib", "SetWTitle") X("InterfaceLib", "BeginUpdate") X("InterfaceLib", "EndUpdate") X("InterfaceLib", "ExitToShell")
    X("InterfaceLib", "SelectWindow") X("InterfaceLib", "SysBeep")
    X("OpenGLLibrary", "aglChoosePixelFormat") X("OpenGLLibrary", "aglCreateContext") X("OpenGLLibrary", "aglSetDrawable") X("OpenGLLibrary", "aglSetCurrentContext") X("OpenGLLibrary", "aglSwapBuffers")
    X("OpenGLLibrary", "aglUpdateContext") X("OpenGLLibrary", "aglGetError") X("OpenGLLibrary", "aglSetFullScreen") X("InterfaceLib", "GetMainDevice") X("InterfaceLib", "HideCursor") X("InterfaceLib", "ShowCursor")
    X("OpenGLLibrary", "glGetString") X("OpenGLLibrary", "glClearColor") X("OpenGLLibrary", "glClear") X("OpenGLLibrary", "glEnable") X("OpenGLLibrary", "glMatrixMode") X("OpenGLLibrary", "glLoadIdentity")
    X("OpenGLLibrary", "glFrustum") X("OpenGLLibrary", "glTranslatef") X("OpenGLLibrary", "glRotatef") X("OpenGLLibrary", "glLightfv") X("OpenGLLibrary", "glMaterialfv") X("OpenGLLibrary", "glMaterialf")
    X("OpenGLLibrary", "glBegin") X("OpenGLLibrary", "glEnd") X("OpenGLLibrary", "glNormal3f") X("OpenGLLibrary", "glVertex3f") X("OpenGLLibrary", "glNewList") X("OpenGLLibrary", "glEndList") X("OpenGLLibrary", "glCallList")
)
enum { InitGraf, InitFonts, InitWindows, InitMenus, InitCursor, NewCWindow, SetPort, WaitNextEvent, FindWindow, DragWindow, TrackGoAway, TickCount, SetWTitle, BeginUpdate, EndUpdate, ExitToShell, SelectWindow, SysBeep,
    aglChoosePixelFormat, aglCreateContext, aglSetDrawable, aglSetCurrentContext, aglSwapBuffers, aglUpdateContext, aglGetError, aglSetFullScreen, GetMainDevice, HideCursor, ShowCursor,
    glGetString, glClearColor, glClear, glEnable, glMatrixMode, glLoadIdentity, glFrustum, glTranslatef, glRotatef, glLightfv, glMaterialfv, glMaterialf, glBegin, glEnd, glNormal3f, glVertex3f, glNewList, glEndList, glCallList };
static float sine(float x) { float r = 1, t = 1; int i; while (x > 3.14159265f) x -= 6.2831853f; for (i = 9; i > 0; i--) r = 1 - x * x / ((2 * i) * (2 * i + 1)) * r; (void)t; return x * r; }
static float sn[49], cs[49], sm[25], cm[25];
#define N(x, y, z) ((void (*)(float, float, float))F(glNormal3f))(x, y, z)
#define V(x, y, z) ((void (*)(float, float, float))F(glVertex3f))(x, y, z)
static void torus(void)
{
    int i, j, k;
    for (i = 0; i < 24; i++) {
        ((void (*)(long))F(glBegin))(5);
        for (j = 0; j <= 48; j++) for (k = 0; k < 2; k++) { int a = i + k; float r = 1.0f + 0.42f * cm[a]; N(cm[a] * cs[j], cm[a] * sn[j], sm[a]); V(r * cs[j], r * sn[j], 0.42f * sm[a]); }
        ((void (*)(void))F(glEnd))();
    }
}
static unsigned char title[256];
static void put(const char *s) { while (*s && title[0] < 250) title[++title[0]] = *s++; }
static void num(long n) { char b[12]; int i = 11; b[11] = 0; do b[--i] = '0' + n % 10; while (n /= 10); put(b + i); }
static unsigned char qd[208]; static short bounds[4] = { 60, 60, 460, 560 }, drag[4] = { 0, 0, 20000, 20000 };
static long want[] = { 4, 5, 12, 16, 73, 0 }, any[] = { 4, 5, 12, 16, 0 }, full[] = { 4, 5, 12, 16, 54, 73, 0 };       /* RGBA, double buffer, depth 16, accelerated (Classic doesn't know AGL_WINDOW) */
static float light[] = { 3, 4, 5, 0 }, red[] = { 0.9f, 0.25f, 0.1f, 1 }, white[] = { 1, 1, 1, 1 };
int main(void)
{
    long w, pf, cx, t0, t, frames = 0, fps[2] = { -1, -1 }, mode = 0, hw = 1, i, dev, start = 0; unsigned short ev[8]; float ang = 0;
    ((void (*)(void *))F(InitGraf))(qd + 204); ((void (*)(void))F(InitFonts))(); ((void (*)(void))F(InitWindows))(); ((void (*)(void))F(InitMenus))(); ((void (*)(void))F(InitCursor))();
    w = ((long (*)(long, void *, void *, long, long, long, long, long))F(NewCWindow))(0, bounds, title, 1, 4, -1, 1, 0); ((void (*)(long))F(SetPort))(w);
    if (FULL) dev = ((long (*)(void))F(GetMainDevice))();
    pf = ((long (*)(void *, long, long *))F(aglChoosePixelFormat))(FULL ? &dev : 0, FULL, FULL ? full : want); if (!pf) { hw = 0; pf = ((long (*)(long, long, long *))F(aglChoosePixelFormat))(0, 0, any); }
    cx = pf ? ((long (*)(long, long))F(aglCreateContext))(pf, 0) : 0;
    if (!cx || !((FULL ? (((long (*)(long, long, long, long, long))F(aglSetFullScreen))(cx, 640, 480, 0, 0) & 255 ? 1 : ((long (*)(long, long, long, long, long))F(aglSetFullScreen))(cx, 800, 600, 0, 0)) : ((long (*)(long, long))F(aglSetDrawable))(cx, w)) & 255) || !(((long (*)(long))F(aglSetCurrentContext))(cx) & 255)) {
        put("OpenGL error "); num(((long (*)(void))F(aglGetError))()); put(pf ? cx ? " (drawable)" : " (context)" : " (pixel format)"); ((void (*)(long, void *))F(SetWTitle))(w, title); cx = 0; }
    for (i = 0; i <= 48; i++) { sn[i] = sine(i * 6.2831853f / 48); cs[i] = sine(i * 6.2831853f / 48 + 1.57079633f); } for (i = 0; i <= 24; i++) { sm[i] = sine(i * 6.2831853f / 24); cm[i] = sine(i * 6.2831853f / 24 + 1.57079633f); }
    if (cx) {
        ((void (*)(float, float, float, float))F(glClearColor))(0.1f, 0.12f, 0.25f, 1); ((void (*)(long))F(glEnable))(0xb71); ((void (*)(long))F(glEnable))(0xb50); ((void (*)(long))F(glEnable))(0x4000);
        ((void (*)(long, long, float *))F(glLightfv))(0x4000, 0x1203, light); ((void (*)(long, long, float *))F(glMaterialfv))(0x404, 0x1602, red); ((void (*)(long, long, float *))F(glMaterialfv))(0x404, 0x1202, white); ((void (*)(long, long, float))F(glMaterialf))(0x404, 0x1601, 40);
        ((void (*)(long))F(glMatrixMode))(0x1701); ((void (*)(double, double, double, double, double, double))F(glFrustum))(-1.25, 1.25, -1, 1, 3, 30); ((void (*)(long))F(glMatrixMode))(0x1700);
        ((void (*)(long, long))F(glNewList))(1, 0x1300); torus(); ((void (*)(void))F(glEndList))();
    }
    t0 = start = ((long (*)(void))F(TickCount))();
    for (;;) {
        if (FULL && cx && ((long (*)(void))F(TickCount))() - start > 1560) { ((long (*)(long))F(aglSetCurrentContext))(0); ((long (*)(long, long))F(aglSetDrawable))(cx, 0); cx = 0; }
        if (((long (*)(long, void *, long, long))F(WaitNextEvent))(0xffff, ev, cx ? 0 : 10, 0) & 255) {
            long where = ev[5] << 16 | ev[6], hit, part; (void)0;
            if (ev[0] == 1) { part = (short)((long (*)(long, long *))F(FindWindow))(where, &hit);
                if (part == 4) { ((void (*)(long, long, void *))F(DragWindow))(hit, where, drag); if (cx) ((long (*)(long))F(aglUpdateContext))(cx); }
                else if (part == 6) { if (((long (*)(long, long))F(TrackGoAway))(hit, where) & 255) ((void (*)(void))F(ExitToShell))(); }
                else if (part == 3) ((void (*)(long))F(SelectWindow))(hit); }
            else if ((ev[0] == 3 && (ev[2] & 255) == 'q') || (ev[0] == 23 && (ev[1] << 16 | ev[2]) == 'aevt' && (ev[5] << 16 | ev[6]) == 'quit')) ((void (*)(void))F(ExitToShell))();
            else if (ev[0] == 6) { ((void (*)(long))F(BeginUpdate))(w); ((void (*)(long))F(EndUpdate))(w); }
        }
        if (!cx) continue;
        ((void (*)(long))F(glClear))(0x4100); ((void (*)(void))F(glLoadIdentity))(); ((void (*)(float, float, float))F(glTranslatef))(0, 0, -5.4f);
        ((void (*)(float, float, float, float))F(glRotatef))(ang, 0.4f, 1, 0.2f); ang += 1.5f; if (ang > 360) ang -= 360;
        if (mode) ((void (*)(long))F(glCallList))(1); else torus();
        ((void (*)(long))F(aglSwapBuffers))(cx); frames++;
        t = ((long (*)(void))F(TickCount))();
        if (t - t0 >= 300) {
            fps[mode] = frames * 60 / (t - t0); title[0] = 0; put((const char *)((void *(*)(long))F(glGetString))(0x1f01)); put(hw ? "" : " (not accelerated)"); put(": ");
            if (fps[0] >= 0) { num(fps[0]); put(" fps by vertex"); } if (fps[1] >= 0) { put(", "); num(fps[1]); put(" fps from a list"); }
            ((void (*)(long, void *))F(SetWTitle))(w, title); mode ^= 1; frames = 0; t0 = ((long (*)(void))F(TickCount))();
        }
    }
}
