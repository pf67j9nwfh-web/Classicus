/* Tests net.c without Mac OS 9: plays a guest on the other end of the socket pair. gcc -o nettest nettest.c ../net.c
   Echo of 300 KB through a local server with every 9th frame lost in each direction; a connection into the guest; refused; ping; ARP. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#include <poll.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <netinet/in.h>
typedef unsigned char u8; typedef unsigned int u32; int net_start(void);
static int win = 20000, fd, lossin, lossout, cin_, cout_; static const u32 ME = 0x0a000105;
static int g16(const u8 *p) { return p[0] << 8 | p[1]; } static u32 g32(const u8 *p) { return (u32)g16(p) << 16 | g16(p + 2); }
static void p16(u8 *p, int v) { p[0] = v >> 8; p[1] = v; } static void p32(u8 *p, u32 v) { p16(p, v >> 16); p16(p + 2, v & 0xffff); }
static int ck(const u8 *p, int n, u32 s) { for (; n > 1; n -= 2, p += 2) s += g16(p); if (n) s += p[0] << 8; while (s >> 16) s = (s & 0xffff) + (s >> 16); return ~s & 0xffff; }
static double now(void) { struct timeval t; gettimeofday(&t, 0); return t.tv_sec + t.tv_usec / 1e6; }
static void out(u8 *f, int proto, u32 to, int n)
{
    memset(f, 2, 6); memcpy(f + 6, "\0\1\2\3\4\5", 6); p16(f + 12, 0x800); memset(f + 14, 0, 20); f[14] = 0x45; p16(f + 16, n + 20); f[22] = 64; f[23] = proto; p32(f + 26, ME); p32(f + 30, to); p16(f + 24, ck(f + 14, 20, 0));
    if (lossout && ++cout_ % 9 == 0) return; send(fd, f, n + 34, 0);
}
static void seg(int sp, u32 to, int dp, u32 seq, u32 ack, int fl, const u8 *d, int n)
{ u8 f[1600]; memset(f + 34, 0, 20); p16(f + 34, sp); p16(f + 36, dp); p32(f + 38, seq); p32(f + 42, ack); f[46] = 0x50; f[47] = fl; p16(f + 48, win); memcpy(f + 54, d, n); p16(f + 50, ck(f + 34, 20 + n, (ME >> 16) + (ME & 65535) + (to >> 16) + (to & 65535) + 6 + 20 + n)); out(f, 6, to, 20 + n); }
static int in(u8 *f, int ms) { struct pollfd p = { fd, POLLIN, 0 }; int n; if (poll(&p, 1, ms) <= 0) return 0; n = recv(fd, f, 2000, 0); if (n > 34 && g16(f + 12) == 0x800) { int k = g16(f + 16) - 20; u32 a = g32(f + 26), b = g32(f + 30);
    if (ck(f + 14, 20, 0)) { puts("bad IP checksum"); exit(1); } if (f[23] == 6 && ck(f + 34, k, (a >> 16) + (a & 65535) + (b >> 16) + (b & 65535) + 6 + k)) { puts("bad TCP checksum"); exit(1); } }
    if (lossin && ++cin_ % 9 == 0) return -1; return n; }
static void *echo(void *a) { int s = *(int *)a, c; char b[8192]; ssize_t n; while ((c = accept(s, 0, 0)) >= 0) { while ((n = read(c, b, sizeof b)) > 0) { ssize_t o = 0, w; while (o < n && (w = write(c, b + o, n - o)) > 0) o += w; } close(c); } return 0; }
static int listener(int *port) { int s = socket(AF_INET, SOCK_STREAM, 0); struct sockaddr_in a; socklen_t l = sizeof a; memset(&a, 0, sizeof a); a.sin_family = AF_INET; bind(s, (void *)&a, sizeof a); listen(s, 4); getsockname(s, (void *)&a, &l); *port = ntohs(a.sin_port); return s; }
#define N 300000
static u8 src[N], dst[N];
static int transfer(int port, int sp)       /* a crude TCP client: go-back-N */
{
    u32 iss = 1000, una = 0, rcv = 0, got = 0, lo = 0x7f000001; int nxt = 0, est = 0, fin = 0, done = 0, n; double t0 = now(), last = 0; u8 f[2000];
    while (!done && now() - t0 < 60) {
        if (!est) { if (now() - last > .3) { seg(sp, lo, port, iss, 0, 2, 0, 0); last = now(); } }
        else { if (now() - last > .4) { nxt = una; last = now(); } while (nxt < N && nxt - una < 16000) { int k = N - nxt < 1000 ? N - nxt : 1000; seg(sp, lo, port, iss + 1 + nxt, rcv, 16, src + nxt, k); nxt += k; } if (una == N && got == N && !fin) { seg(sp, lo, port, iss + 1 + N, rcv, 17, 0, 0); fin = 1; last = now(); } else if (fin && now() - last > .35) fin = 0; }
        n = in(f, 20); if (n < 54 || f[23] != 6 || g16(f + 36) != sp) continue;
        { int h = (f[46] >> 4) * 4, k = g16(f + 16) - 20 - h, fl = f[47]; u32 q = g32(f + 38), a = g32(f + 42) - iss - 1;
          if (fl & 4) { printf("reset "); return !est; }
          if (fl & 2) { rcv = q + 1; est = 1; seg(sp, lo, port, iss + 1, rcv, 16, 0, 0); continue; }
          if (a <= N + 1 && a > una) { una = a > N ? N : a; last = now(); if (a == N + 1) fin = 2; }
          if (q == rcv && k > 0) { memcpy(dst + got, f + 34 + h, k); got += k; rcv += k; } if (k > 0 || fl & 1) { if (q + k == rcv && fl & 1) { rcv++; done = 1; } seg(sp, lo, port, iss + 1 + (fin ? N + 1 : una), rcv, 16, 0, 0); } }
    }
    printf("%u of %d back in %.1f s ", got, N, now() - t0); return done && got == N && !memcmp(src, dst, N);
}
static void *source(void *a) { int s = *(int *)a, c = accept(s, 0, 0), o = 0, n; while (o < N && (n = write(c, src + o, N - o)) > 0) o += n; close(c); return 0; }
/* The guest takes nothing for five seconds (a Save dialog is open), then has room again: how long until it gets the next byte? */
static double closed_window(int port, int sp)
{
    u32 lo = 0x7f000001, rcv = 0, iss = 9000; int est = 0, got = 0, n, shut = 0; double t0 = now(), t1 = 0, r = -1; u8 f[2000]; win = 20000; seg(sp, lo, port, iss, 0, 2, 0, 0);
    while (now() - t0 < 25 && r < 0) {
        if (shut && !t1 && now() - t0 > 5) { win = 20000; t1 = now(); seg(sp, lo, port, iss + 1, rcv, 16, 0, 0); }
        n = in(f, 20); if (n < 54 || f[23] != 6 || g16(f + 36) != sp) continue;
        { int h = (f[46] >> 4) * 4, k = g16(f + 16) - 20 - h; u32 q = g32(f + 38); if (f[47] & 2) { rcv = q + 1; est = 1; seg(sp, lo, port, iss + 1, rcv, 16, 0, 0); continue; } if (!est || !k) continue;
          if (shut && !t1) { seg(sp, lo, port, iss + 1, rcv, 16, 0, 0); continue; }          /* no room: dropped */
          if (q == rcv) { if (t1) r = now() - t1; if (memcmp(f + 34 + h, src + got, k)) return -1; got += k; rcv += k; if (got > 30000) { shut = 1; win = 0; } } seg(sp, lo, port, iss + 1, rcv, 16, 0, 0); }
    }
    seg(sp, lo, port, iss + 1, rcv, 4, 0, 0); win = 20000; return r;
}
int main(void)
{
    int s, p, i, n, ok, q = 0; pthread_t t; u8 f[2000]; static int ls; fd = net_start(); for (i = 0; i < N; i++) src[i] = i * 7 ^ i >> 8;
    memset(f, 0, 60); memset(f, 255, 6); memcpy(f + 6, "\0\1\2\3\4\5", 6); p16(f + 12, 0x806); p16(f + 14, 1); p16(f + 16, 0x800); f[18] = 6; f[19] = 4; p16(f + 20, 1); memcpy(f + 22, f + 6, 6); p32(f + 28, ME); p32(f + 38, 0x0a000101); send(fd, f, 60, 0);
    n = in(f, 1000); ok = n >= 42 && g16(f + 20) == 2 && g32(f + 28) == 0x0a000101; printf("ARP: %s\n", ok ? "ok" : "FAILED"); q |= !ok;
    p32(f + 28, ME); p32(f + 38, ME); p16(f + 20, 1); send(fd, f, 60, 0); ok = in(f, 300) == 0; printf("ARP for its own address stays unanswered: %s\n", ok ? "ok" : "FAILED"); q |= !ok;
    ls = listener(&p); pthread_create(&t, 0, echo, &ls);
    printf("echo: "); ok = transfer(p, 2001); puts(ok ? "ok" : "FAILED"); q |= !ok;
    lossin = lossout = 1; printf("echo, every 9th frame lost: "); ok = transfer(p, 2002); puts(ok ? "ok" : "FAILED"); q |= !ok; lossin = lossout = 0;
    { int d; static int x; double w; pthread_t t2; x = listener(&d); pthread_create(&t2, 0, source, &x); w = closed_window(d, 2004); ok = w >= 0 && w < 0.2; printf("window closed for 5 s, then open: next byte after %.2f s %s\n", w, ok ? "ok" : "FAILED"); q |= !ok; }
    { int d; int x = listener(&d); close(x); printf("refused: "); ok = transfer(d, 2003); puts(ok ? "ok" : "FAILED"); q |= !ok; }
    memset(f, 0, 100); f[34] = 8; p16(f + 38, 77); p16(f + 40, 1); p16(f + 36, ck(f + 34, 40, 0)); out(f, 1, 0x7f000001, 40); for (i = 0; i < 20 && ((n = in(f, 100)) < 42 || f[23] != 1); i++) ; ok = n >= 42 && !f[34] && g16(f + 38) == 77; printf("ping: %s\n", ok ? "ok" : "FAILED"); q |= !ok;
    { struct sockaddr_in a; u32 is, ra; int rp; char b[10] = ""; while (in(f, 100)) ; memset(f, 0, 60); p16(f + 12, 0x88b5); f[14] = 6; f[15] = 1; p16(f + 16, 8765); send(fd, f, 18, 0); usleep(200000);
      s = socket(AF_INET, SOCK_STREAM, 0); memset(&a, 0, sizeof a); a.sin_family = AF_INET; a.sin_port = htons(8765); a.sin_addr.s_addr = htonl(0x7f000001); ok = !connect(s, (void *)&a, sizeof a);
      n = in(f, 1000); ok &= n >= 54 && f[47] == 2 && g16(f + 36) == 8765; is = g32(f + 38); ra = g32(f + 26); rp = g16(f + 34); seg(8765, ra, rp, 5000, is + 1, 18, 0, 0); write(s, "hello", 5);
      for (i = 0; i < 20; i++) { n = in(f, 100); if (n >= 59 && !memcmp(f + 54, "hello", 5)) break; } ok &= i < 20; seg(8765, ra, rp, 5001, is + 6, 24, (u8 *)"world", 5); { struct pollfd pf = { s, POLLIN, 0 }; poll(&pf, 1, 2000); recv(s, b, 5, MSG_DONTWAIT); } ok &= !strcmp(b, "world");
      printf("connection into Mac OS 9: %s\n", ok ? "ok" : "FAILED"); q |= !ok; }
    return q;
}
