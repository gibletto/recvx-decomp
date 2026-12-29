/* Pad, vibration, clock and startup functions used by ps2_sg_pad.c, ps2_sg_pdvib.c, ps2_sg_syrtc.c and others. */
#include <time.h>
#include "host.h"
#include "../../../ps2/veronica/prog/ps2_dummy.h"
#include "../../../ps2/veronica/prog/main.h"
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <process.h>
#else
#include <unistd.h>
#endif

/* ---- pads: a DualShock 2 that has finished every request */
int scePadInit(int m) { return 1; }
int scePadPortOpen(int p, int s, void *b) { return 1; }
int scePadPortClose(int p, int s) { return 1; }
int scePadGetState(int p, int s) { return host_pad_here(p) ? 6 : 0; }
int scePadInfoMode(int p, int s, int what, int i) { return what == 2 ? 2 : 7; }
int scePadSetMainMode(int p, int s, int o, int l) { return 1; }
int scePadGetReqState(int p, int s) { return 0; }
int scePadSetActAlign(int p, int s, const u_char *d) { return 1; }
int scePadSetActDirect(int p, int s, const u_char *d) { host_rumble(p, d[0], d[1]); return 1; }
int scePadInfoPressMode(int p, int s) { return 1; }
int scePadEnterPressMode(int p, int s) { return 1; }
int scePadRead(int p, int s, u_char *r)
{
    int lx, ly, rx, ry; unsigned b = host_pad(p, &lx, &ly, &rx, &ry);
    static const unsigned press[12] = { 0x2000, 0x8000, 0x1000, 0x4000, 0x10, 0x20, 0x40, 0x80, 4, 8, 1, 2 };
    r[0] = 0; r[1] = 0x79; r[2] = ~(b >> 8); r[3] = ~b; r[4] = rx; r[5] = ry; r[6] = lx; r[7] = ly;
    for (int i = 0; i < 12; i++) r[8 + i] = b & press[i] ? 255 : 0;
    return 32;
}

static int bcd(int v) { return v / 10 << 4 | v % 10; }
int sceCdReadClock(sceCdCLOCK *c)
{
    time_t t = time(NULL); struct tm *m = localtime(&t);
    if (host_fast) { t = 946684800; m = gmtime(&t); }
    memset(c, 0, sizeof *c); c->second = bcd(m->tm_sec); c->minute = bcd(m->tm_min); c->hour = bcd(m->tm_hour);
    c->day = bcd(m->tm_mday); c->month = bcd(m->tm_mon + 1); c->year = bcd(m->tm_year % 100);
    return 1;
}
void FlushCache(int w) {}
int sceGsSyncV(int m) { return 0; }
void sceVu0UnitMatrix(sceVu0FMATRIX m) { memset(m, 0, 64); m[0][0] = m[1][1] = m[2][2] = m[3][3] = 1; }
unsigned int Ps2BitCount(unsigned v) { unsigned n = 0; for (v--; v; v >>= 1) n++; return n; }   /* the power of two that holds v */

/* ---- start, and the game's own restart: the console booted the program again */
static char **args;
void host_restart(void)
{
    host_close();
#ifdef _WIN32
    _execv(args[0], (const char *const *)args);
#else
    execv("/proc/self/exe", args);
#endif
    host_quit(1);
}
#undef main
int main(int argc, char **argv)
{
    args = argv;
    if (argc > 1) { char b[600]; snprintf(b, sizeof b, "CVX_DISC=%s", argv[1]); putenv(strdup(b)); }
    njUserInit();
    while (njUserMain() >= NJD_USER_CONTINUE) njWaitVSync();
    host_quit(0);
}
#ifdef _WIN32
char *index(const char *s, int c) { return strchr(s, c); }
#endif
void _builtin_set_imask(int m) {}
void sceSSyn_SetOutputMode(int m) {}
void _Init_ScissorSystem(void) {}
