/* Disc access for gdFs*, sceCd* and ADXF_*. The first two block, ADXF reads are served by a thread. */
#include "../../../ps2/veronica/prog/types.h"
#include <SDL.h>
#include "files.h"
#include "host.h"
#include "../snd/snd.h"

static Disc *disc; static SDL_mutex *dl, *ql; static SDL_cond *qc;

static struct part { DiscFile f; int n; uint32_t (*e)[2]; int stat; } parts[32];
typedef struct { int used; volatile int stat; DiscFile f; char *to; uint32_t want, done; uint64_t t; int p, id; } XF;  /* stat: 1 stop, 2 reading, 3 read, 4 error */
static XF xf[16], *volatile now; static volatile int room = -1; static volatile uint64_t last_read; static int rdlog;

/* A read holds dl, and the game may wait for that: a CHD is unpacked in smaller pieces */
static uint32_t piece = 65536;

int files_find(const char *name, DiscFile *f)
{
    int ok; while (*name == '\\' || *name == '/') name++;
    SDL_LockMutex(dl); ok = disc_find(disc, name, f); SDL_UnlockMutex(dl); return ok;
}
int files_read(const DiscFile *f, uint32_t off, uint32_t n, void *to)
{
    uint32_t have = off >= f->size ? 0 : f->size - off; int ok;
    if (have > n) have = n;
    SDL_LockMutex(dl); ok = !have || disc_read_at(disc, f, off, have, to); SDL_UnlockMutex(dl);
    if (!ok) { static int said; if (!said++) fprintf(stderr, "disc: sector %u can't be read, the image is damaged or incomplete\n", (unsigned)(f->lsn + off / DISC_SECTOR)); }
    if (have < n) memset((char *)to + have, 0, n - have);
    return ok;
}
int files_afs(int p, int id, DiscFile *f)
{
    if (p < 0 || p > 31 || id < 0 || id >= parts[p].n) return 0;
    f->lsn = parts[p].f.lsn + parts[p].e[id][0] / DISC_SECTOR; f->size = parts[p].e[id][1];
    return f->size != 0;
}

static int read_some(void)
{
    for (int i = 0; i < 16; i++) {
        XF *x = &xf[i]; uint32_t n;
        SDL_LockMutex(ql); if (x->stat == 2) now = x; SDL_UnlockMutex(ql);
        if (now != x) continue;
        last_read = host_us();
        n = x->want - x->done; if (n > piece) n = piece;
        int ok = files_read(&x->f, x->done, n, x->to + x->done);
        SDL_LockMutex(ql);
        now = NULL;
        if (x->stat == 2) { x->done += n; if (!ok) x->stat = 4; else if (x->done >= x->want) { x->stat = 3; if (rdlog) fprintf(stderr, "READ %d/%d %u KB in %.1f ms\n", x->p, x->id, (unsigned)(x->want >> 10), (host_us() - x->t) / 1000.0); } }
        SDL_UnlockMutex(ql);
        return 1;
    }
    return 0;
}
static int SDLCALL reader(void *u)
{
    host_thread(0);
    for (;;) {
        int busy = adx_service(); busy |= read_some();
        if (!busy) { SDL_LockMutex(ql); SDL_CondWaitTimeout(qc, ql, 8); SDL_UnlockMutex(ql); }
    }
    return 0;
}
/* MiSTer has some 340 MB to spare and the console had none: while nothing else is read, the rooms near this one (they follow each other
   on the disc) are read once, so that Linux keeps them in memory and a door does not wait for the card. Linux takes the memory back when it
   is wanted. CVX_AHEAD=n: so many rooms each way, 0 none. */
enum { ROOMS = 17 };
static int SDLCALL ahead(void *u)
{
    static uint8_t had[512]; static char b[65536]; int n = getenv("CVX_AHEAD") ? atoi(getenv("CVX_AHEAD")) : 30;
    host_thread(0); SDL_SetThreadPriority(SDL_THREAD_PRIORITY_LOW);
    for (;;) {
        int at = room, i, id = -1; DiscFile f;
        SDL_Delay(200);
        if (at < 0 || !parts[ROOMS].n) continue;
        for (i = 0; i <= 2 * n && id < 0; i++) { int k = at + (i & 1 ? (i + 1) / 2 : -i / 2); if (k >= 0 && k < 512 && k < parts[ROOMS].n && !had[k]) id = k; }
        if (id < 0) continue;
        had[id] = 1;
        if (!files_afs(ROOMS, id, &f)) continue;
        for (uint32_t o = 0; o < f.size; o += sizeof b) {
            while (host_us() - last_read < 1000000) SDL_Delay(100);
            SDL_LockMutex(dl); i = disc_warm(disc, &f, o, sizeof b); SDL_UnlockMutex(dl);
            if (!i) files_read(&f, o, sizeof b, b);
            SDL_Delay(12);
        }
        if (rdlog) fprintf(stderr, "AHEAD %d for %d\n", id, at);
    }
    return 0;
}
void files_kick(void) { if (host_fast) return; SDL_CondSignal(qc); }
void files_pump(void) { if (!host_fast) return; while (adx_service() | read_some()); }

void files_open(void)
{
    const char *p = getenv("CVX_DISC"), *why = "";
    if (disc) return;
    dl = SDL_CreateMutex(); ql = SDL_CreateMutex(); qc = SDL_CreateCond();
    if (!p || !(disc = disc_open(p, &why))) { fprintf(stderr, "disc %s: %s\n", p ? p : "(set CVX_DISC)", why); host_quit(1); }
    if (disc_packed(disc)) piece = 16384;
    DiscFile exe;
    if (!disc_find(disc, "SLUS_201.84", &exe)) {
        fprintf(stderr, "disc %s: not the US PS2 disc of Code: Veronica X (SLUS-20184), no SLUS_201.84 on it. Other releases don't work.\n", p); host_quit(1);
    }
    rdlog = getenv("CVX_RDLOG") != NULL;
    if (!host_fast) { SDL_DetachThread(SDL_CreateThread(reader, "disc", NULL)); if (!getenv("CVX_AHEAD") || atoi(getenv("CVX_AHEAD"))) SDL_DetachThread(SDL_CreateThread(ahead, "ahead", NULL)); }
}

/* ---- the console's disc library, as far as ps2_sg_gd.c and ps2_sg_syrtc.c use it */
int sceCdInit(int m) { return 1; }
int sceCdDiskReady(int m) { return 2; }
int sceCdSearchFile(sceCdlFILE *o, const char *name)
{
    DiscFile f;
    if (!files_find(name, &f)) { fprintf(stderr, "no %s on this disc\n", name); f.lsn = f.size = 0; }
    o->lsn = f.lsn; o->size = f.size; return 1;
}
int sceCdRead(unsigned lsn, unsigned n, void *to, sceCdRMode *m)
{
    DiscFile f = { lsn, n * DISC_SECTOR }; if (!files_read(&f, 0, n * DISC_SECTOR, to)) host_quit(1); return 1;
}
int sceCdSync(int m) { return 0; }
int sceCdGetError(void) { return 0; }

/* ---- CRI's file layer: partitions are the AFS archives */
typedef void *XFH;
Sint32 ADXF_LoadPartitionNw(Sint32 id, Char8 *name, void *dir, void *info)
{
    struct part *p = &parts[id & 31]; uint32_t h[2]; DiscFile f;
    files_open();
    p->stat = 4;
    if (!files_find(name, &f)) return -1;
    if (!files_read(&f, 0, 8, h)) host_quit(1);         /* files_read said why; the game would crash */
    if ((h[0] & 0xFFFFFF) != 0x534641) return -1;   /* MULTSPQ1 and 2 have a space after AFS, not a zero */
    free(p->e); p->f = f; p->n = h[1]; p->e = malloc(p->n * 8); if (!files_read(&f, 8, p->n * 8, p->e)) host_quit(1); p->stat = 3;
    return 0;
}
Sint32 ADXF_GetPtStat(Sint32 id) { return parts[id & 31].stat; }
static XF *slot(const DiscFile *f)
{
    for (int i = 0; i < 16; i++) if (!xf[i].used) { memset(&xf[i], 0, sizeof *xf); xf[i].used = 1; xf[i].stat = 1; xf[i].f = *f; return &xf[i]; }
    return NULL;
}
ADXF ADXF_OpenAfs(Sint32 p, Sint32 id)
{
    DiscFile f; XF *x = files_afs(p, id, &f) ? slot(&f) : NULL;
    if (x) { x->p = p; x->id = id; if (p == ROOMS) room = id; }
    return (ADXF)x;
}
ADXF ADXF_Open(Char8 *name, void *a) { DiscFile f; return files_find(name, &f) ? (ADXF)slot(&f) : NULL; }
Sint32 ADXF_GetFsizeByte(ADXF h) { return ((XF *)h)->f.size; }
Sint32 ADXF_GetFsizeSct(ADXF h) { return (((XF *)h)->f.size + 2047) / 2048; }
Sint32 ADXF_ReadNw32(ADXF h, Sint32 n, void *to)
{
    XF *x = (XF *)h;
    x->to = to; x->want = n * 2048; x->done = 0; x->t = last_read = host_us(); __sync_synchronize(); x->stat = x->want ? 2 : 3;
    files_kick(); return n;
}
Sint32 ADXF_GetStat(ADXF h) { return ((XF *)h)->stat; }
Sint32 ADXF_Stop(ADXF h)
{
    XF *x = (XF *)h;
    int busy;
    /* the piece being read now still lands in the buffer: wait for it */
    SDL_LockMutex(ql); if (x->stat == 2) x->stat = 1; busy = now == x; SDL_UnlockMutex(ql);
    while (busy) { SDL_Delay(1); SDL_LockMutex(ql); busy = now == x; SDL_UnlockMutex(ql); }
    return 0;
}
void ADXF_Close(ADXF h) { ADXF_Stop(h); ((XF *)h)->used = 0; }
void ADXPS2_Lock(void) {}
void ADXPS2_Unlock(void) {}
