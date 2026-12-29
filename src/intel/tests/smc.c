/* code that changes: the translator, told by icbi, against the interpreter. smc [count [seed]] */
#define _GNU_SOURCE
#include "../ppc.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <signal.h>
#include <unistd.h>
#define CB 0x30000000u
#define NW 3000            /* words of code: three pages */
static u32 z; static int nohost(ppc *c, u32 pc) { return 0; } static u64 tb(void) { return 5; }
static u32 rnd(void) { return (u32)random() ^ (u32)random() << 11; }
extern u32 h_icbi(ppc *, u32); extern void jit_flush_all(void);
static int up; static u32 code[NW]; static long cur; static void al(int s) { printf("round %ld hangs\n", cur); _exit(1); }
/* only instructions without memory: arithmetic, compares, branches ahead and small loops with a limit */
static u32 one(int k)
{
    u32 q = rnd() % 16, d = rnd() % 32, a = 1 + rnd() % 31, b = rnd() % 32;
    if (q < 5) return 14u << 26 | d << 21 | a << 16 | (rnd() & 0xffff);
    if (q < 7) return 31u << 26 | d << 21 | a << 16 | b << 11 | 266 << 1;
    if (q == 7) return 31u << 26 | d << 21 | a << 16 | b << 11 | 316 << 1;
    if (q == 8) return 21u << 26 | d << 21 | a << 16 | (rnd() & 0xfffe) | (rnd() & 1);
    if (q == 9) return 11u << 26 | (rnd() % 8) << 23 | a << 16 | (rnd() & 0xffff);
    if (q < 13 && k < NW - 200) return 16u << 26 | (rnd() % 2 ? 12 : 4) << 21 | (rnd() % 32) << 16 | 4 * (1 + rnd() % 150);
    if (q == 13 && k < NW - 200) return 18u << 26 | 4 * (1 + rnd() % 190);
    if (q == 14 && k > 200) return 16u << 26 | 16 << 21 | ((-4 * (int)(1 + rnd() % 150)) & 0xfffc);
    return 24u << 26 | a << 21 | d << 16 | (rnd() & 0xffff);
}
int main(int ac, char **av)
{
    static ppc a, b; long t, n = ac > 1 ? atol(av[1]) : 200000, bad = 0, same = 0, chg = 0; int k; u8 *m = mmap((void *)(sizeof(void *) == 4 ? 0x40000000ul : 0ul), 0x40000000, 3, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    srandom(ac > 2 ? atol(av[2]) : 1); ppc_is_host = nohost; ppc_timebase = tb; signal(SIGALRM, al); b.mem = m; a.mem = m;
    for (k = 0; k < NW; k++) st32(&b, CB + 4 * k, code[k] = k == NW - 1 ? 0x44000002 : one(k));
    for (t = 0; t < n; t++) { int r = rnd() % 4, w; cur = t; if (!(t & 1023)) alarm(20);
        if (!up) r = 0; for (w = 0; w < r; w++) { int p = rnd() % (NW - 1), l = 1 + rnd() % (rnd() % 4 ? 3 : 40), q; if (rnd() % 3 == 0) l = -l;      /* negative: written again as it was */
            for (q = p; q < p + abs(l) && q < NW - 1; q++) { if (l > 0) code[q] = one(q), chg++; else same++; st32(&b, CB + 4 * q, code[q]); }
            for (q = p & ~7; q < p + abs(l) && q < NW; q += 8) { b.r[3] = CB + 4 * q + 4 * (rnd() % 8); h_icbi(&b, 31u << 26 | 3 << 11 | 982 << 1); } }
        for (k = 0; k < 32; k++) a.r[k] = rnd() % 2 ? rnd() : rnd() % 100;
        a.cr = rnd(); set_xer(&a, 0); a.lr = CB; a.ctr = 1 + rnd() % 6; a.pc = CB + 4 * (rnd() % (NW - 1)); a.pollp = &z; ppc_set_rounding(&a); a.ex = 0; { u8 *mm = m; b = a; b.mem = a.mem = mm; }
        ppc_run(&a, 20000); if (a.ex == EX_STOP) continue; ppc_run_fast(&b, 1000000); up = 1;
        if (a.ex != b.ex || a.pc != b.pc || memcmp(a.r, b.r, sizeof a.r) || a.cr != b.cr || a.ctr != b.ctr) { if (bad++ < 5) printf("round %ld: pc %x/%x ex %d/%d\n", t, a.pc, b.pc, a.ex, b.ex); }
    }
    printf("%ld of %ld differ; %ld instructions changed, %ld written again unchanged\n", bad, n, chg, same); return bad != 0;
}
