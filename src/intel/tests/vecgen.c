/* run on a Mac with a G4 or G5: records what each AltiVec instruction does with random operands, for vectest.c
   gcc -faltivec -o vecgen vecgen.c && ./vecgen > vec.dat      a record: instruction, A, B, C, D before, vscr before; D, vscr, cr after (big-endian) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <altivec.h>
extern void sys_icache_invalidate(void *, size_t);
typedef unsigned int u32;
static const unsigned short vx[] = { 0,64,128,384,512,576,640,768,832,896,1024,1088,1152,1408,1536,1600,1664,1792,1856,1920,2,66,130,258,322,386,514,578,642,770,834,898,1026,1090,1154,1282,1346,1410,4,68,132,260,324,388,516,580,644,772,836,900,
 452,708,1036,1100,8,72,264,328,520,584,776,840,10,74,1034,1098,266,330,394,458,522,586,650,714,12,76,140,268,332,396,14,78,142,206,270,334,398,462,782,526,590,654,718,846,974,1028,1092,1156,1220,1284,1540,1544,1800,1608,1672,1928,
 6,70,134,198,454,710,518,582,646,774,838,902,966,1030,1094,1158,1222,1478,1734,1542,1606,1670,1798,1862,1926,1990 }, imm[] = { 524,588,652,780,844,908,778,842,906,970 }, va[] = { 32,33,34,36,37,38,39,40,41,42,43,44,46,47 };
static u32 rnd(void) { return (u32)random() ^ (u32)random() << 11; }
static void fill(u32 *w, int kind) { int k; for (k = 0; k < 4; k++) { u32 r = rnd(); union { float f; u32 u; } x;
    if (kind == 1) { x.f = ((int)r >> 8) / (float)(1 << (rnd() % 24)); r = x.u; } else if (kind == 2) { static const u32 sp[] = { 0, 0x80000000, 0x7f800000, 0xff800000, 0x7fc00001, 0xffc12345, 0x7f812345, 0x3f800000, 0xbf800000, 0x4b000000, 0x4f000000, 0xcf000000, 0x4f800000, 0x3f000000, 0x7f7fffff, 0x00800000 }; r = sp[r % 16]; }
    else if (kind == 3) r = (r & 1 ? 0x7fff7fff : 0x80008000) ^ (rnd() & 0x00030003); else if (kind == 4) r = r & 0x1f1f1f1f; w[k] = r; } }
int main(void)
{
    u32 *code = mmap(0, 4096, 7, MAP_ANON | MAP_PRIVATE, -1, 0); static u32 v[24] __attribute__((aligned(16))); int t, n = sizeof vx / 2 + sizeof imm / 2 + sizeof va / 2; u32 i, cr; void (*fn)(void) = (void (*)(void))code; srandom(42);
    for (t = 0; t < n * 60; t++) {
        int k = t % n, fl; i = 4u << 26 | 4 << 21 | 1 << 16 | 2 << 11;
        if (k < (int)(sizeof vx / 2)) i |= vx[k]; else if ((k -= sizeof vx / 2) < (int)(sizeof imm / 2)) i = (i & ~0x1f0000) | (rnd() & 31) << 16 | imm[k]; else { k -= sizeof imm / 2; i |= va[k] | (va[k] == 44 ? rnd() & 15 : 3) << 6; }
        fl = ((i & 0x3f) == 10 || (i & 0x3f) >= 46 || ((i & 0x3f) == 6 && ((i & 0x3ff) == 198 || (i & 0x3ff) == 454 || (i & 0x3ff) == 710 || (i & 0x3ff) == 966)));
        fill(v, fl ? 1 + (rnd() % 3 == 0) : rnd() % 3 ? 0 : 3); fill(v + 4, fl ? 1 + (rnd() % 3 == 0) : rnd() % 3 ? 0 : 3 + rnd() % 2); fill(v + 8, fl ? 1 + (rnd() % 3 == 0) : 0); fill(v + 12, 0); if (rnd() % 8 == 0) memcpy(v + 4, v, 16); if (rnd() % 16 == 0) v[5] = v[1];
        v[16] = v[17] = v[18] = 0; v[19] = 0x10000 | (rnd() & 1);
        code[0] = i; code[1] = 0x4e800020; sys_icache_invalidate(code, 8);
        fwrite(&i, 4, 1, stdout); fwrite(v, 4, 20, stdout);
        asm volatile("mtctr %2\nlvx v5,0,%3\nmtvscr v5\nlvx v1,0,%1\naddi r9,%1,16\nlvx v2,0,r9\naddi r9,%1,32\nlvx v3,0,r9\naddi r9,%1,48\nlvx v4,0,r9\nli r10,0\nmtcrf 255,r10\nbctrl\nstvx v4,0,r9\nmfvscr v5\nstvx v5,0,%3\nmfcr %0"
            : "=r" (cr) : "b" (v), "r" (fn), "b" (v + 16) : "r9", "r10", "lr", "ctr", "memory", "v1", "v2", "v3", "v4", "v5", "cr0", "cr1", "cr5", "cr6", "cr7");
        fwrite(v + 12, 4, 8, stdout); fwrite(&cr, 4, 1, stdout);
    }
    return 0;
}
