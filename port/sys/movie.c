/* Movie playback. Decodes ahead on a thread and syncs to audio. Replaces ps2_MovieFunc.c, ps2_sfd_mw.c and mwwrap.c. */
#include "../../../ps2/veronica/prog/types.h"
#include "../../../ps2/veronica/prog/ps2_MovieFunc.h"
#include <SDL.h>
#include "files.h"
#include "host.h"
#include "../gl/rd.h"
#include "../movie/mpeg2.h"
#include "../movie/pss.h"
#include "../snd/snd.h"

extern unsigned Ps2_vcount;
RMI_WORK rmi;

enum { AHEAD = 6, LEAD = 24000 };                   /* pictures ready; frames of sound read before pictures are decoded */
#define PICTURE 1601.6                              /* sound frames in one: 48000 * 1001 / 30000 */

static struct { uint8_t *px; int no, w, h, room; } q[AHEAD];
static volatile int qr, qn, done, quit;             /* first ready one, how many; the last is in the queue; the thread shall end */
static SDL_mutex *l, *ml; static SDL_cond *wake, *news;     /* l: the queue; ml: the sound's place, and the movie being there for movie_mix */
static SDL_Thread *th; static DiscFile file; static Pss *s; static M2 *m;
static int on, begun, last, pic_w, pic_h;           /* a movie is open; it runs; the picture on the screen */
static float gain, gain_to; static float rect[4];
static unsigned before, pos; static uint64_t mixed_at; static int mixes;     /* sound frames played, before and after the last mix */

/* ---------------------------------------------------------------- the thread */

static int rd_file(void *a, uint32_t off, uint32_t n, void *to) { return files_read(&file, off, n, to); }

static double due(void)                             /* the picture that belongs to the sound now, with its fraction */
{
    double c; uint64_t t;
    SDL_LockMutex(ml);
    t = (host_us() - mixed_at) * 48 / 1000;
    if (!begun) c = 0;
    else if (!mixes) c = t > 24000 ? t : 0;         /* no sound device: time alone */
    else c = before + (t < pos - before ? t : pos - before);
    SDL_UnlockMutex(ml);
    return c / PICTURE;
}
static void put(const M2Pic *p, int no)
{
    int i, need = p->w * p->h * 4;
    SDL_LockMutex(l); i = (qr + qn) % AHEAD; SDL_UnlockMutex(l);      /* only this thread adds, so the place stays free */
    if (q[i].room < need) { free(q[i].px); q[i].px = malloc(need); q[i].room = q[i].px ? need : 0; }
    if (q[i].px) m2_rgba(p, q[i].px);
    q[i].no = no; q[i].w = p->w; q[i].h = p->h;
    SDL_LockMutex(l); qn += q[i].px != NULL; SDL_CondSignal(news); SDL_UnlockMutex(l);
}
static int SDLCALL work(void *u)
{
    host_thread(0);
    int all = s == NULL, no = 0;                    /* all: the file is read */
    while (!quit) {
        const uint8_t *d; int n, r; M2Pic p;
        if (!all && pss_pcm_all(s) < LEAD && (r = pss_more(s))) {
            all = r < 0;
            SDL_LockMutex(l); SDL_CondSignal(news); SDL_UnlockMutex(l);
            continue;
        }
        if (qn < AHEAD) {
            d = s ? pss_picture(s, &n) : NULL;
            if (d) {
                r = m2_picture(m, d, n, !host_fast && no + 1 < due(), &p); pss_drop(s);
                if (r < 0) { fprintf(stderr, "movie: not a kind we play\n"); break; }
                if (r == 1) put(&p, no);
                no += r != 0;
                continue;
            }
            if (all) { if (s && m2_flush(m, &p)) put(&p, no); break; }
            if ((r = pss_more(s))) { all = r < 0; continue; }
        }
        SDL_LockMutex(l); if (!quit) SDL_CondWaitTimeout(wake, l, 10); SDL_UnlockMutex(l);
    }
    SDL_LockMutex(l); done = 1; SDL_CondSignal(news); SDL_UnlockMutex(l);
    return 0;
}
static int ready(void) { return done || (qn >= AHEAD - 1 && pss_pcm_all(s) >= LEAD / 2); }

/* ---------------------------------------------------------------- sound */

void movie_mix(float *lr, int n)
{
    const int16_t *a; int k, left = n;
    if (!ml) return;
    if (host_fast && begun && s && !(rmi.uiContFlag & 2)) {     /* tests must not depend on how fast the thread is */
        SDL_LockMutex(l);
        for (int i = 0; i < 200 && !done && pss_pcm_all(s) < n; i++) { SDL_CondSignal(wake); SDL_CondWaitTimeout(news, l, 10); }
        SDL_UnlockMutex(l);
    }
    SDL_LockMutex(ml);
    if (on && begun) {
        before = pos; mixed_at = host_us(); mixes++;
        if (!(rmi.uiContFlag & 2)) {
            float step = (gain_to - gain) / n;
            while (s && left && (k = pss_pcm(s, &a)) > 0) {
                if (k > left) k = left;
                for (int i = 0; i < k; i++) { gain += step; lr[i * 2] += a[i * 2] * gain; lr[i * 2 + 1] += a[i * 2 + 1] * gain; }
                pss_pcm_used(s, k); lr += k * 2; left -= k;
            }
            /* the pictures wait for sound that is late, but not for sound that is over */
            gain = gain_to; pos += done ? n : n - left;
        }
    }
    SDL_UnlockMutex(ml);
}

/* ---------------------------------------------------------------- the calls */

void StopMw(void)
{
    if (!on) return;
    SDL_LockMutex(ml); on = begun = 0; SDL_UnlockMutex(ml);
    SDL_LockMutex(l); quit = 1; SDL_CondSignal(wake); SDL_UnlockMutex(l);
    if (th) SDL_WaitThread(th, NULL);
    th = NULL;
    pss_close(s); m2_close(m); s = NULL; m = NULL; rmi.uiContFlag &= ~1;
    for (int i = 0; i < AHEAD; i++) { free(q[i].px); q[i].px = NULL; q[i].room = 0; }
}
void PlayMw2(char *name, int mode, void *mp, void *pp, int pause)
{
    char path[64];
    if (on) return;
    if (!ml) { l = SDL_CreateMutex(); wake = SDL_CreateCond(); news = SDL_CreateCond(); ml = SDL_CreateMutex(); }
    snprintf(path, sizeof path, "MOVIE\\%s", name);
    memset(&rmi, 0, sizeof rmi);                    /* the pause asked for here was lost on the console too */
    rmi.uiContFlag = 1; rmi.iMovieState = 1; rmi.iMovieFrame = Ps2_vcount;
    rmi.MVCancelButton = strcmp(name, "MV_016.PSS") ? 0x100 : 0x800;
    qr = qn = done = quit = begun = mixes = 0; last = -1; pic_w = 0; pos = before = 0; gain = gain_to = 1;
    if (!files_find(path, &file)) fprintf(stderr, "no %s on this disc\n", path);
    else if ((s = pss_open(rd_file, NULL, file.size))) m = m2_open();
    on = 1;
    /* without a thread or a file the movie is over as soon as it starts */
    if (!(th = SDL_CreateThread(work, "movie", NULL))) done = 1;
}

static void picture(void)
{
    int want = last + 1, i, skip = 0;
    if (!host_fast) {
        double t = due();
        if (want < t - 1.25) want = t;              /* late: leave some out */
        else if (want > t + 1.25) return;           /* early: this one stays */
    }
    SDL_LockMutex(l);
    if (host_fast) while (!qn && !done) { SDL_CondSignal(wake); SDL_CondWaitTimeout(news, l, 10); }
    while (qn - skip > 1 && q[(qr + skip) % AHEAD].no < want) skip++;
    qr = (qr + skip) % AHEAD; qn -= skip; i = qn ? qr : -1;
    SDL_UnlockMutex(l);
    if (i < 0) { if (done) rmi.iMovieState = 3; return; }
    if (q[i].no > want && !host_fast) return;       /* its time comes; the ones before it were left out */
    pic_w = q[i].w; pic_h = q[i].h; last = q[i].no;
    rd_quad_pixels(q[i].px, pic_w, pic_h, rect[0], rect[1], rect[2], rect[3]);
    SDL_LockMutex(l); qr = (qr + 1) % AHEAD; qn--; SDL_CondSignal(wake); SDL_UnlockMutex(l);
}
int PlayMwMain(void)
{
    int before_last = last;
    if (!on) return 1;
    if (rmi.iMovieState == 3) { StopMw(); return 0; }
    if (rmi.iMovieState == 1) {
        SDL_LockMutex(l);
        if (host_fast) while (!ready()) { SDL_CondSignal(wake); SDL_CondWaitTimeout(news, l, 10); }
        if (ready()) rmi.iMovieState = 2;
        SDL_UnlockMutex(l);
        return 1;
    }
    if (!(rmi.uiContFlag & 2)) {
        if (!begun) { SDL_LockMutex(ml); mixed_at = host_us(); begun = 1; SDL_UnlockMutex(ml); }
        picture();
    }
    if (last == before_last && pic_w) rd_quad_pixels(NULL, pic_w, pic_h, rect[0], rect[1], rect[2], rect[3]);
    return 1;
}
int GetMwStatus(void) { return rmi.iMovieState; }
void RestartMw(void) { rmi.uiContFlag &= ~2; }
void SetMwVolume(int v) { float g = (v + 999) / 999.0f; gain_to = g < 0 ? 0 : g > 1 ? 1 : g; }
int GetSfdFadeRate(void) { return 0; }
int GetMwPlayTimeEx(void) { return (double)(int)(Ps2_vcount - rmi.iMovieFrame) / 29.0 * 100; }
/* The console drew from x 0 and 16 lines down (1824 where the picture begins at 1808), whatever x was. */
void SetSfdDislpaySize(float x, float y, float w, float h) { rect[0] = 0; rect[1] = y + 16; rect[2] = w; rect[3] = y + 16 + h; }

void InitMwSystem(unsigned m_, void *p) {}
void ReinitMwSystem(void *p) {}
void ExitMwSystem(void) {}
void mwPlyPreInitSofdec(void) {}
void mwPlyStartFrame(void) {}
void mwPlySetDispMode(int a, int b, int c, int d) {}
int mwPlyCalcWorkSofdec(int a, int b, int c, int d, int e) { return 2048; }
