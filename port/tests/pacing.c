/* Frame pacing (sys/host.c) with a simulated clock and a 59.94 Hz screen. Run by pacing.sh.
   Every tick of the game has to take two display frames, whether it draws one frame or two. */
#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include "../sys/host.h"
#include "../gl/rd.h"

enum { HZ_US = 16683 };
static uint64_t now_us = 1000000; static int interval; static uint64_t shown;
int cvx_60 = 1;

/* the driver: a swap returns once the screen has started `interval` refreshes since the last one (driver/src/swap_rule.h: PND_VSYNC, PND_HZ) */
void SDL_GL_SwapWindow(SDL_Window *w)
{
    const char *v = getenv("PND_VSYNC"), *h = getenv("PND_HZ"); int hz = h ? atoi(h) : 0, n = v ? atoi(v) : interval;
    if (hz && !(v && !atoi(v))) n = hz < 45 ? 2 : 1;
    if (n > 0) { uint64_t r = now_us / HZ_US; if (r < shown + n) { r = shown + n; now_us = r * HZ_US; } shown = r; }
}
int SDL_GL_SetSwapInterval(int n) { interval = n; return 0; }
Uint64 SDL_GetPerformanceCounter(void) { return now_us; }
Uint64 SDL_GetPerformanceFrequency(void) { return 1000000; }
void SDL_Delay(Uint32 ms) { now_us += ms ? ms * 1000 : 50; }

/* the rest of what host.c links to */
SDL_bool SDL_SetHint(const char *a, const char *b) { return SDL_TRUE; }
int SDL_Init(Uint32 f) { return 0; }
void SDL_Quit(void) {}
const char *SDL_GetError(void) { return ""; }
int SDL_GL_SetAttribute(SDL_GLattr a, int v) { return 0; }
SDL_Window *SDL_CreateWindow(const char *t, int x, int y, int w, int h, Uint32 f) { return (SDL_Window *)1; }
SDL_GLContext SDL_GL_CreateContext(SDL_Window *w) { return (SDL_GLContext)1; }
int SDL_ShowCursor(int t) { return 0; }
int SDL_PollEvent(SDL_Event *e) { return 0; }
const Uint8 *SDL_GetKeyboardState(int *n) { static Uint8 k[SDL_NUM_SCANCODES]; return k; }
int SDL_NumJoysticks(void) { return 0; }
SDL_bool SDL_IsGameController(int i) { return SDL_FALSE; }
SDL_GameController *SDL_GameControllerOpen(int i) { return NULL; }
void SDL_GameControllerClose(SDL_GameController *c) {}
SDL_bool SDL_GameControllerGetAttached(SDL_GameController *c) { return SDL_FALSE; }
Uint8 SDL_GameControllerGetButton(SDL_GameController *c, SDL_GameControllerButton b) { return 0; }
Sint16 SDL_GameControllerGetAxis(SDL_GameController *c, SDL_GameControllerAxis a) { return 0; }
int SDL_GameControllerRumble(SDL_GameController *c, Uint16 a, Uint16 b, Uint32 ms) { return 0; }
struct rd_stats rd_stat; int rd_dither;
void rd_shot(const char *n) {}
void rd_sharp(int on) {}
void files_open(void) {}
void files_pump(void) {}
void snd_open(void) {}
void snd_step(int us) {}
void host_thread(int g) {}
void host_prof(int s) {}
unsigned cheat_bot(void) { return 0; }

static int halves_seen;
/* a tick of play: gl/prim.c's cvx_passes, cvx_between and Ps2SwapDBuff; work: what drawing each frame takes */
static int play(int work)
{
    int n = 0, mids = cvx_60 && host_can60();
    host_half(mids); halves_seen += mids; now_us += work;
    if (mids) { n = host_swap_mid(); now_us += work; }
    return n + host_swap();
}
/* a tick of anything else (title, item screen, map, options, door, film): the main task does not run, so no cvx_passes */
static int other(int work) { now_us += work; return host_swap(); }

static int bad;
static void run(const char *name, int (*tick)(int), int ticks, int work, double want, int want_mids)
{
    uint64_t t0 = now_us; int n = 0, i; double rate, frames; halves_seen = 0;
    for (i = 0; i < ticks; i++) n += tick(work);
    rate = ticks * 1e6 / (now_us - t0); frames = n * 1e6 / (now_us - t0);
    int ok = rate > want * 0.99 && rate < want * 1.01 && frames > 59.94 * 0.98 && frames < 59.94 * 1.02 && halves_seen == want_mids * ticks;
    if (!ok) bad++;
    printf("%-34s %6.2f ticks/s, %6.2f vsyncs/s counted, %3.0f %% with two frames  %s\n", name, rate, frames, 100.0 * halves_seen / ticks, ok ? "ok" : "WRONG");
}
int main(void)
{
    host_video();
    run("title", other, 600, 4000, 29.97, 0);
    run("play, 60 fps", play, 1800, 9000, 29.97, 1);
    run("item screen after play at 60 fps", other, 600, 4000, 29.97, 0);
    run("play at 60 fps again", play, 600, 9000, 29.97, 1);
    run("one tick of a door", other, 1, 4000, 29.97, 0);
    run("play at 60 fps again", play, 600, 9000, 29.97, 1);
    cvx_60 = 0;
    run("play, 30 fps", play, 600, 20000, 29.97, 0);
    run("item screen after play at 30 fps", other, 600, 4000, 29.97, 0);
    return bad != 0;
}
