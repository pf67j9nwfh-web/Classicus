/* AltiVec against vecgen's records from a real G4: vectest vec.dat [1: with the translator] */
#include "../ppc.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <sys/mman.h>
static u32 z; static int nohost(ppc *c, u32 pc) { return 0; } static u32 g(const u8 *p) { return (u32)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static void setv(ppc *c, int n, const u8 *p) { int k; for (k = 0; k < 16; k++) ((u8 *)c->v[n])[15 - k] = p[k]; } static u32 word(ppc *c, int n, int k) { return ((u32 *)c->v[n])[3 - k]; }
int main(int ac, char **av)
{
    static u8 r[120]; static ppc c; static int bad[2048], tot[2048], shown[2048]; long n = 0, nb = 0; int k; FILE *f = fopen(av[1], "rb"); u8 *mem = mmap(0, 0x100000000ull, 3, MAP_PRIVATE | MAP_ANON | MAP_NORESERVE, -1, 0); ppc_is_host = nohost;
    while (fread(r, 120, 1, f) == 1) {
        u32 i = g(r), xo = (i & 63) >= 32 ? i & 63 : i & 2047; int e = 0, est = xo == 266 || xo == 330 || xo == 394 || xo == 458;
        memset(&c, 0, sizeof c); c.mem = mem; c.pollp = &z; c.pc = 0x1000; ppc_set_rounding(&c); st32(&c, 0x1000, i); st32(&c, 0x1004, 0x44000002);
        for (k = 0; k < 4; k++) setv(&c, 1 + k, r + 4 + 16 * k); c.vscr = g(r + 80);
        if (ac > 2) { jit_flush_all(); ppc_run_fast(&c, 100); } else ppc_run(&c, 100);
        for (k = 0; k < 4; k++) { u32 a = word(&c, 4, k), b = g(r + 84 + 4 * k); if (a != b) { if (est) { float x, y; memcpy(&x, &a, 4); memcpy(&y, &b, 4); if (fabs(x - y) <= fabs(y) / 4096 * (xo == 266 || xo == 330 ? 1 : 2) || (xo >= 394 && fabs(x - y) < 1. / 32)) continue; } e |= 1; } }
        if (c.pc != 0x1004) e |= 8; if (c.vscr != g(r + 112)) e |= 2; if (c.cr != g(r + 116)) e |= 4; n++; tot[xo]++;
        if (e) { nb++; bad[xo]++; if (shown[xo]++ < 2) { printf("xo %u %08x e%d A", xo, i, e); for (k = 0; k < 16; k++) printf(" %08x%s", g(r + 4 + 4 * k), k % 4 == 3 ? " |" : ""); printf(" got"); for (k = 0; k < 4; k++) printf(" %08x", word(&c, 4, k)); printf(" want"); for (k = 0; k < 4; k++) printf(" %08x", g(r + 84 + 4 * k)); printf(" vscr %x/%x cr %x/%x\n", c.vscr, g(r + 112), c.cr, g(r + 116)); } }
    }
    for (k = 0; k < 2048; k++) if (bad[k]) printf("xo %d: %d of %d\n", k, bad[k], tot[k]); printf("%ld tests, %ld differ\n", n, nb); return 0;
}
