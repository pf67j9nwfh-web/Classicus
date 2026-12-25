/* compares the engine with recorded results of a real PowerPC system (tools: gen.c) */
#include "../ppc.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#ifdef HAVE_JIT
extern void ppc_run_fast(ppc *, u64);
#endif
static u32 z; static u32 b(const u8 *p) { u32 v; memcpy(&v, p, 4); return __builtin_bswap32(v); } static u64 b8(const u8 *p) { u64 v; memcpy(&v, p, 8); return __builtin_bswap64(v); }
static int nohost(ppc *c, u32 pc) { return 0; }
int main(int ac, char **av)
{
    FILE *f = fopen(av[1], "rb"); static u8 r[264]; static ppc c; long n = 0, bad = 0; static int per[4096]; int fast = ac > 2; u8 *mem = mmap(0, 0x100000000ull, 3, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    ppc_is_host = nohost;
    while (fread(r, 264, 1, f) == 1) {
        u32 i = b(r), ma = b(r + 4), k, e = 0; const u8 *in = r + 8, *out = r + 136; char why[400] = ""; int fpr[4] = { 4, 1, 2, 3 };
        memset(&c, 0, sizeof c); c.mem = mem; c.pollp = &z; c.pc = 0x1000; ppc_set_rounding(&c);
        st32(&c, 0x1000, i); st32(&c, 0x1004, 0x44000002);
        for (k = 0; k < 5; k++) c.r[3 + k] = b(in + 4 * k); c.cr = b(in + 20); set_xer(&c, b(in + 24)); for (k = 0; k < 4; k++) c.f[fpr[k]].u = b8(in + 32 + 8 * k); memcpy(mem + ma, in + 64, 64);
#ifdef HAVE_JIT
        if (fast) { extern void jit_flush_all(void); jit_flush_all(); ppc_run_fast(&c, 100); } else
#endif
        ppc_run(&c, 100);
        if (c.pc != 0x1004) { e = 1; sprintf(why + strlen(why), " pc %x ex %d", c.pc, c.ex); }
        for (k = 0; k < 5; k++) if (c.r[3 + k] != b(out + 4 * k)) { e = 1; sprintf(why + strlen(why), " r%d %08x!=%08x", 3 + k, c.r[3 + k], b(out + 4 * k)); }
        if (c.cr != b(out + 20)) { e = 1; sprintf(why + strlen(why), " cr %08x!=%08x", c.cr, b(out + 20)); }
        if (get_xer(&c) != b(out + 24)) { e = 1; sprintf(why + strlen(why), " xer %08x!=%08x", get_xer(&c), b(out + 24)); }
        for (k = 0; k < 4; k++) if (c.f[fpr[k]].u != b8(out + 32 + 8 * k)) { e = 1; sprintf(why + strlen(why), " f%d %016llx!=%016llx", fpr[k], (unsigned long long)c.f[fpr[k]].u, (unsigned long long)b8(out + 32 + 8 * k)); }
        if (memcmp(mem + ma, out + 64, 64)) { e = 1; strcat(why, " mem"); }
        n++; if (e) { int key = (i >> 26) << 6 | ((i >> 26) == 59 || ((i >> 26) == 63 && (i & 32)) ? i >> 1 & 31 : (i >> 1) & 63); bad++; if (per[key]++ < 4) printf("%08x op %d xo %d: r3-7 %x %x %x %x %x cr %x xer %x f %016llx %016llx %016llx %016llx:%s\n", i, i >> 26, i >> 1 & 1023, b(in), b(in+4), b(in+8), b(in+12), b(in+16), b(in+20), b(in+24), (unsigned long long)b8(in+40), (unsigned long long)b8(in+48), (unsigned long long)b8(in+56), (unsigned long long)b8(in+32), why); }
    }
    printf("%ld tests, %ld differ\n", n, bad); return 0;
}
