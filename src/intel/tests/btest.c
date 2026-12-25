/* random programs: the translator against the interpreter. btest vectors [count [seed]] */
#define _GNU_SOURCE
#include "../ppc.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#define CB 0x30000000u
#define MB 0x100000u
#include <signal.h>
static long curt; static ppc a, b; static u32 *cprog; static void al(int s) { int k; for (k = 0; k < 48; k++) printf("%08x%c", cprog[k], k % 8 == 7 ? 10 : 32); printf("a pc %x icount %ld b pc %x ctr %x/%x\n", a.pc, (long)a.icount, b.pc, a.ctr, b.ctr); printf("seed %ld hangs\n", curt); fflush(stdout); _exit(1); }
static u32 z; static int nohost(ppc *c, u32 pc) { return 0; } static u64 tb(void) { return 0x123456789aull; }
static u32 rnd(void) { return (u32)random() ^ (u32)random() << 11; }
static u8 *mkmem(u8 **win) { int fd = memfd_create("m", 0); u32 k; u8 *m; ftruncate(fd, MB); m = mmap(0, (1ull << 32) + 65536, 3, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0); for (k = 0; k < 4096; k++) if (k != CB / MB) mmap(m + (u64)k * MB, MB, 3, MAP_SHARED | MAP_FIXED, fd, 0); mmap(m + CB, MB, 3, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0); *win = m; return m; }
int main(int ac, char **av)
{
    static u32 ins[60000]; static u8 r[264]; int n = 0, k, bad = 0; long t, cnt = ac > 2 ? atol(av[2]) : 20000; u8 *w1, *w2, *m1 = mkmem(&w1), *m2 = mkmem(&w2); static u8 init[MB]; FILE *f = fopen(av[1], "rb");
    while (n < 60000 && fread(r, 264, 1, f) == 1) ins[n++] = r[0] << 24 | r[1] << 16 | r[2] << 8 | r[3];
    ppc_is_host = nohost; ppc_timebase = tb; for (k = 0; k < MB; k++) init[k] = rnd();
    for (t = ac > 3 ? atol(av[3]) : 0, cnt += t; t < cnt; t++) {
        u32 prog[64]; curt = t; cprog = prog; signal(SIGALRM, al); alarm(3); int len = 8 + rnd() % 40; srandom(t * 7919 + 1); len = 8 + rnd() % 40;
        for (k = 0; k < len; k++) {
            u32 i = ins[rnd() % n], q = rnd() % 20;
            if (q == 0 && k < len - 3) i = 16u << 26 | (rnd() % 2 ? 12 : 4) << 21 | (rnd() % 32) << 16 | (4 * (1 + rnd() % (len - k - 1)));
            else if (q == 1 && k > 4) i = 16u << 26 | (rnd() % 2 ? 16 : rnd() % 2 ? 0 : 8) << 21 | (rnd() % 32) << 16 | ((-4 * (int)(1 + rnd() % 4)) & 0xfffc);
            else if (q == 2) i = 19u << 26 | (rnd() % 0x8000) << 11 | (u32[]){ 0, 33, 129, 193, 225, 257, 289, 417, 449 }[rnd() % 9] << 1;
            else if (q == 3) i = 31u << 26 | (rnd() % 32) << 21 | (u32[]){ 0x7c0802a6, 0x7c0902a6, 0x7c0803a6, 0x7c0102a6, 0x7c0103a6, 0x7c000026, 0x7c0ff120, 0x7c000400 }[rnd() % 8]; 
            else if (q == 5 || q == 6) { static const u16 vm[] = { 103, 231, 359, 487, 6, 38, 7, 39, 71, 135, 167, 199 }, vo[] = { 0, 128, 1220, 1156, 1028, 1092, 12, 268, 652, 43 | 5 << 6, 42 | 9 << 6, 44 | 7 << 6, 46 | 3 << 6, 1030, 1158, 10, 512, 1540, 34 | 2 << 6, 780 };
                i = rnd() % 3 ? 31u << 26 | (rnd() % 0x8000) << 11 | vm[rnd() % 12] << 1 : 4u << 26 | (rnd() % 0x8000) << 11 | vo[rnd() % 20]; }
            else if (q == 4) i = (rnd() % 2 ? 46u : 47u) << 26 | (24 + rnd() % 8) << 21 | (rnd() % 32) << 16 | (rnd() & 0xfffc);
            else { u32 o = i >> 26; i = (i & ~0x03e00000u) | (rnd() % 32) << 21; if (o != 10 && o != 11 && (o != 31 || (i >> 1 & 1023) != 144)) ; 
                i = (i & ~0x001f0000u) | (rnd() % 32) << 16; if (o == 31 && (i >> 1 & 1023) != 824 && (i >> 1 & 1023) != 144 && (i >> 1 & 1023) != 339 && (i >> 1 & 1023) != 467) i = (i & ~0xf800u) | (rnd() % 32) << 11;
                if ((o == 33 || o == 35 || o == 37 || o == 39 || o == 41 || o == 43 || o == 45 || o == 49 || o == 51 || o == 53 || o == 55 || o == 31) && (!(i >> 16 & 31) || (i >> 16 & 31) == (i >> 21 & 31))) { if ((i >> 21 & 31) == 9) i ^= 1 << 21; i = (i & ~0x001f0000u) | 9 << 16; }
                if ((i >> 26 == 10 || i >> 26 == 11)) i &= ~0x600000u; if (i >> 26 == 31 && ((i >> 1 & 1023) == 0 || (i >> 1 & 1023) == 32)) i &= ~0x600001u; if (i >> 26 == 31 && ((i >> 1 & 1023) == 339 || (i >> 1 & 1023) == 467)) i = ins[0], i = 0x60000000;
                if (o == 31 && ((i >> 1 & 1023) == 533 || (i >> 1 & 1023) == 597 || (i >> 1 & 1023) == 491 + 512 || (i >> 1 & 1023) == 598)) i = 0x60000000; }
            prog[k] = i;
        }
        prog[len] = 0x44000002; if (ac > 4) prog[atoi(av[4])] = 0x44000002; memset(&a, 0, sizeof a);
        for (k = 0; k < 32; k++) { a.r[k] = rnd() % 3 ? rnd() : rnd() % 100; a.f[k].d = rnd() % 2 ? (double)(int)rnd() : (double)(float)((int)rnd() / 65536.0); a.v[k][0] = (u64)rnd() << 32 | rnd(); a.v[k][1] = (u64)rnd() << 32 | rnd(); } a.vscr = 0x10000; a.cr = rnd(); set_xer(&a, rnd() % 3 ? rnd() % 100 : rnd()); a.ctr = 1 + rnd() % 12; a.lr = CB; a.pc = CB; a.pollp = &z; ppc_set_rounding(&a);
        b = a; a.mem = m1; b.mem = m2; memcpy(m1, init, MB); memcpy(m2, init, MB); memset(m1 + CB, 0, MB); memset(m2 + CB, 0, MB); memset(m1 + (1ull << 32), 0, 256); memset(m2 + (1ull << 32), 0, 256); for (k = 0; k <= len; k++) { st32(&a, CB + 4 * k, prog[k]); st32(&b, CB + 4 * k, prog[k]); }
        ppc_run(&a, 3000); if (a.ex == EX_STOP) continue; { int ch = 0; for (k = 0; k <= len; k++) ch |= ld32(&a, CB + 4 * k) != prog[k]; if (ch) continue; } jit_flush_all(); ppc_run_fast(&b, 3000); { extern long exs[16], tot; exs[a.ex]++; tot += a.icount; }
        { char w[4000] = ""; if (a.pc != b.pc || a.ex != b.ex) sprintf(w, " pc %x/%x ex %d/%d", a.pc, b.pc, a.ex, b.ex);
          for (k = 0; k < 32; k++) if (a.r[k] != b.r[k]) sprintf(w + strlen(w), " r%d %x/%x", k, a.r[k], b.r[k]); if (a.cr != b.cr) sprintf(w + strlen(w), " cr %x/%x", a.cr, b.cr); if (get_xer(&a) != get_xer(&b)) sprintf(w + strlen(w), " xer %x/%x", get_xer(&a), get_xer(&b));
          if (a.lr != b.lr || a.ctr != b.ctr) sprintf(w + strlen(w), " lr %x/%x ctr %x/%x", a.lr, b.lr, a.ctr, b.ctr);
          for (k = 0; k < 32; k++) if (a.f[k].u != b.f[k].u) sprintf(w + strlen(w), " f%d %llx/%llx", k, (long long)a.f[k].u, (long long)b.f[k].u); if (memcmp(a.v, b.v, sizeof a.v) || a.vscr != b.vscr) strcat(w, " vectors"); if (memcmp(m1, m2, MB)) strcat(w, " mem");
          if (ac > 4) printf("pc %x cr %x ctr %x\n", a.pc, a.cr, a.ctr); if (*w) { bad++; if (bad < 12) { printf("seed %ld:%s\n", t, w); if (bad < 4 || cnt - t < 2) for (k = 0; k <= len; k++) printf("%08x%c", prog[k], k % 8 == 7 ? '\n' : ' '); puts(""); } } }
    }
    { extern long exs[16], tot; for (k = 0; k < 12; k++) printf("ex%d:%ld ", k, exs[k]); printf("instrs %ld\n", tot); } printf("%d of %ld differ\n", bad, cnt); return 0;
}
long exs[16], tot;
