/* A Mac OS 9 application: which QuickDraw 3D RAVE engines there are, and a turning, shaded shape drawn with the best one. */
#include "os9.h"
IMPORTS(
    X("InterfaceLib", "InitGraf") X("InterfaceLib", "InitFonts") X("InterfaceLib", "InitWindows") X("InterfaceLib", "InitMenus") X("InterfaceLib", "InitCursor") X("InterfaceLib", "NewCWindow") X("InterfaceLib", "SetPort")
    X("InterfaceLib", "WaitNextEvent") X("InterfaceLib", "TickCount") X("InterfaceLib", "SetWTitle") X("InterfaceLib", "BeginUpdate") X("InterfaceLib", "EndUpdate") X("InterfaceLib", "ExitToShell")
    X("InterfaceLib", "MoveTo") X("InterfaceLib", "DrawString") X("InterfaceLib", "GetMainDevice") X("InterfaceLib", "FindWindow") X("InterfaceLib", "DragWindow")
    X("QuickDraw\252 3D Accelerator", "QADeviceGetFirstEngine") X("QuickDraw\252 3D Accelerator", "QADeviceGetNextEngine") X("QuickDraw\252 3D Accelerator", "QAEngineGestalt") X("QuickDraw\252 3D Accelerator", "QADrawContextNew") X("InterfaceLib", "TrackGoAway")
)
enum { InitGraf, InitFonts, InitWindows, InitMenus, InitCursor, NewCWindow, SetPort, WaitNextEvent, TickCount, SetWTitle, BeginUpdate, EndUpdate, ExitToShell, MoveTo, DrawString, GetMainDevice, FindWindow, DragWindow,
    QADeviceGetFirstEngine, QADeviceGetNextEngine, QAEngineGestalt, QADrawContextNew, TrackGoAway };
static unsigned char qd[208], title[256], line[256]; static short bounds[4] = { 120, 100, 520, 600 }, drag[4] = { 0, 0, 20000, 20000 };
struct ctx { void *priv, *version, *setFloat, *setInt, *setPtr, *getFloat, *getInt, *getPtr, *drawPoint, *drawLine, *drawTriGouraud, *drawTriTexture, *drawVGouraud, *drawVTexture, *drawBitmap, *renderStart, *renderEnd, *renderAbort, *flush, *sync; };
struct v { float x, y, z, invW, r, g, b, a; };
struct dev { long type, gdev; };
static void put(unsigned char *t, const char *s) { while (*s && t[0] < 250) t[++t[0]] = *s++; }
static void num(unsigned char *t, long n) { char b[12]; int i = 11; b[11] = 0; if (n < 0) { put(t, "-"); n = -n; } do b[--i] = '0' + n % 10; while (n /= 10); put(t, b + i); }
static float sine(float x) { float r = 1; int i; while (x > 3.14159265f) x -= 6.2831853f; for (i = 9; i > 0; i--) r = 1 - x * x / ((2 * i) * (2 * i + 1)) * r; return x * r; }
/* a TVector of the library, called from code that has none */
static long tcall[] = { 0x7c0802a6, 0x429f0005, 0x7d8802a6, 0x7c0803a6, 0x818c001c, 0x800c0000, 0x804c0004, 0x7c0903a6, 0x4e800420, 0, 0x7c0802a6, 0x429f0005, 0x7d8802a6, 0x7c0803a6, 0x818c001c, 0x800c0000, 0x804c0004, 0x7c0903a6, 0x4e800420, 0,
    0x7c0802a6, 0x429f0005, 0x7d8802a6, 0x7c0803a6, 0x818c001c, 0x800c0000, 0x804c0004, 0x7c0903a6, 0x4e800420, 0, 0x7c0802a6, 0x429f0005, 0x7d8802a6, 0x7c0803a6, 0x818c001c, 0x800c0000, 0x804c0004, 0x7c0903a6, 0x4e800420, 0 };
#define T(n) ((void *)&tcall[10 * (n)])
int main(void)
{
    struct dev d; long w, e, best = 0, fast, bestfast = -1, y = 24, err, t0, t, frames = 0; struct ctx *c = 0; unsigned short ev[8]; float a = 0;
    ((void (*)(void *))F(InitGraf))(qd + 204); ((void (*)(void))F(InitFonts))(); ((void (*)(void))F(InitWindows))(); ((void (*)(void))F(InitMenus))(); ((void (*)(void))F(InitCursor))();
    w = ((long (*)(long, void *, void *, long, long, long, long, long))F(NewCWindow))(0, bounds, title, 1, 4, -1, 1, 0); ((void (*)(long))F(SetPort))(w);
    d.type = 1; d.gdev = ((long (*)(void))F(GetMainDevice))();
    for (e = ((long (*)(void *))F(QADeviceGetFirstEngine))(&d); e; e = ((long (*)(void *, long))F(QADeviceGetNextEngine))(&d, e)) {
        long n = 0, vendor = 0, id = 0, opt = 0; char name[128]; name[0] = 0; fast = 0;
        ((long (*)(long, long, void *))F(QAEngineGestalt))(e, 5, &n); if (n > 0 && n < 127) { ((long (*)(long, long, void *))F(QAEngineGestalt))(e, 6, name); name[n] = 0; }
        ((long (*)(long, long, void *))F(QAEngineGestalt))(e, 1, &fast); ((long (*)(long, long, void *))F(QAEngineGestalt))(e, 2, &vendor); ((long (*)(long, long, void *))F(QAEngineGestalt))(e, 3, &id);
        line[0] = 0; put(line, name); put(line, "  vendor "); num(line, vendor); put(line, "  engine "); num(line, id); put(line, "  accelerates "); num(line, fast);
        ((void (*)(long, long))F(MoveTo))(12, y); ((void (*)(void *))F(DrawString))(line); y += 18; if ((fast != 0) > bestfast) { bestfast = fast != 0; best = e; }
    }
    { long r[4]; r[0] = bounds[1] + 20; r[1] = bounds[1] + 480; r[2] = bounds[0] + 110; r[3] = bounds[0] + 385;      /* TQARect: left, right, top, bottom; on the device */
      err = best ? ((long (*)(void *, long *, void *, long, long, struct ctx **))F(QADrawContextNew))(&d, r, 0, best, 2 /* double buffer */, &c) : -1; }
    title[0] = 0; if (err || !c) { c = 0; put(title, "RAVE: no context, error "); num(title, err); } else put(title, "RAVE"); ((void (*)(long, void *))F(SetWTitle))(w, title);
    if (c) { tcall[9] = (long)c->renderStart; tcall[19] = (long)c->renderEnd; tcall[29] = (long)c->drawTriGouraud; tcall[39] = (long)c->setFloat;
        ((void (*)(void *, long, float))T(3))(c, 1, 1); ((void (*)(void *, long, float))T(3))(c, 2, 0.1f); ((void (*)(void *, long, float))T(3))(c, 3, 0.12f); ((void (*)(void *, long, float))T(3))(c, 4, 0.3f); }
    t0 = ((long (*)(void))F(TickCount))();
    for (;;) {
        if (((long (*)(long, void *, long, long))F(WaitNextEvent))(0xffff, ev, c ? 0 : 10, 0) & 255) {
            if ((ev[0] == 3 && (ev[2] & 255) == 'q') || (ev[0] == 23 && (ev[1] << 16 | ev[2]) == 'aevt' && (ev[5] << 16 | ev[6]) == 'quit')) ((void (*)(void))F(ExitToShell))();
            else if (ev[0] == 1) { long where = ev[5] << 16 | ev[6], hit; if ((short)((long (*)(long, long *))F(FindWindow))(where, &hit) == 6 && ((long (*)(long, long))F(TrackGoAway))(hit, where) & 255) ((void (*)(void))F(ExitToShell))(); }
            else if (ev[0] == 6) { ((void (*)(long))F(BeginUpdate))(w); ((void (*)(long))F(EndUpdate))(w); }
        }
        if (!c) continue;
        { int i; ((void (*)(void *, void *, void *))T(0))(c, 0, 0);
          for (i = 0; i < 24; i++) { struct v p[3]; int k; float s = 1.0f;
              for (k = 0; k < 3; k++) { float q = a + (i + (k == 2)) * 6.2831853f / 24, r = k == 0 ? 0 : 125; while (q > 6.28f) q -= 6.2831853f; p[k].x = 230 + r * sine(q + 1.5708f); p[k].y = 137 + r * sine(q); p[k].z = 0.5f; p[k].invW = 1; p[k].a = 1;
                  p[k].r = k == 0 ? 1 : i % 3 == 0; p[k].g = k == 0 ? 1 : i % 3 == 1; p[k].b = k == 0 ? 1 : i % 3 == 2; } (void)s;
              ((void (*)(void *, void *, void *, void *, long))T(2))(c, &p[0], &p[1], &p[2], 0); }
          ((long (*)(void *, void *))T(1))(c, 0); a += 0.02f; if (a > 6.28f) a -= 6.2831853f; frames++; }
        t = ((long (*)(void))F(TickCount))();
        if (t - t0 >= 300) { title[0] = 0; put(title, bestfast ? "RAVE, accelerated: " : "RAVE, software: "); num(title, frames * 60 / (t - t0)); put(title, " fps"); ((void (*)(long, void *))F(SetWTitle))(w, title); frames = 0; t0 = ((long (*)(void))F(TickCount))(); }
    }
}
