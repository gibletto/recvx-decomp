/* Window, timing, input and scripted test runs.
   CVX_FAST=1: run unthrottled. CVX_SCRIPT=file: input script, "frame BUTTONS length" per line (+n: relative frame).
   CVX_SHOTS=dir, CVX_SHOT_AT="10,20-40/5": save screenshots. CVX_FRAMES=n: exit after n frames. CVX_LOG=file: frame times. */
#ifdef CVX_PINEDRA
#include <dlfcn.h>
#endif
#include <SDL.h>
#include <signal.h>
#include "host.h"
#include "../gl/rd.h"
#include "../snd/snd.h"
#include "files.h"

int host_frame, host_fast;
static SDL_Window *win; static SDL_GLContext ctx;
static SDL_GameController *pad[2]; static int last_frame = -1; static const char *shots; static FILE *flog;
static uint64_t next_us, frame_t0;

uint64_t host_us(void)
{
    static uint64_t f; if (!f) f = SDL_GetPerformanceFrequency();
    uint64_t c = SDL_GetPerformanceCounter(); return c / f * 1000000 + c % f * 1000000 / f;
}
/* the log stays in memory until the end: writing to the card in play would be a part of what it measures */
int cvx_view;                                           /* 1: a scene or first person; 2: play; 3: play, and what cannot be seen is known (gl/vis.h) */
enum { LOGCOLS = 16, LOGMAX = 36000 };
static int (*rec)[LOGCOLS], nrec; static unsigned pictures;
static void log_out(void)
{
    if (!flog) return;
    for (int i = 0; i < nrec; i++) for (int j = 0; j < LOGCOLS; j++) fprintf(flog, "%d%c", rec[i][j], j == LOGCOLS - 1 ? '\n' : ',');
    fclose(flog); flog = NULL;
}
void host_close(void) { log_out(); fflush(NULL); SDL_Quit(); }
extern int cvx_60;                                      /* two frames a tick (gl/prim.c) */
#ifdef CVX_PINEDRA
/* a normal exit: Pinedra's driver puts the ARM's clock and the screen back from its exit handler */
void host_quit(int code) { log_out(); fflush(NULL); exit(code); }
static volatile sig_atomic_t told; static void tell(int s) { (void)s; told = 1; }
/* our lines in MiSTer's OSD (mister/osd.txt); drivers before 0.5.86 have no such calls, older cores answer -1 */
static void osd(void)
{
    static int (*value)(const char *), (*pressed)(const char *); static int looked;
    if (!looked) { looked = 1; value = (int (*)(const char *))dlsym(RTLD_DEFAULT, "pnd_gl_osd_value"); pressed = (int (*)(const char *))dlsym(RTLD_DEFAULT, "pnd_gl_osd_pressed"); }
    if (value) { rd_sharp(value("filter") == 1); if (!getenv("CVX_60")) cvx_60 = value("rate") != 1; if (!getenv("CVX_DITHER")) rd_dither = value("shades") != 1; }
    if (pressed && pressed("quit") == 1) host_quit(0);
}
#else
void host_quit(int code) { host_close(); _exit(code); }
#endif

/* ---- scripts */
static struct { int at, len; unsigned b; } *scr; static int nscr;
static const struct { const char *n; unsigned b; } names[] = {
    { "SELECT", 0x100 }, { "L3", 0x200 }, { "R3", 0x400 }, { "START", 0x800 }, { "UP", 0x1000 }, { "RIGHT", 0x2000 }, { "DOWN", 0x4000 }, { "LEFT", 0x8000 },
    { "L2", 1 }, { "R2", 2 }, { "L1", 4 }, { "R1", 8 }, { "TRI", 0x10 }, { "CIRCLE", 0x20 }, { "CROSS", 0x40 }, { "SQUARE", 0x80 } };
/* A script with a line "@game" is played in two halves: until a new game starts, DOWN and START in turn, whatever the title's
   timing; then frames count from 0 again, for the script, the frames and CVX_FRAMES. */
static int two_halves, in_game;
void host_mark_game(void) { if (two_halves && !in_game) { in_game = 1; host_frame = 0; } }
static void script(const char *path)
{
    FILE *f = fopen(path, "r"); char l[256], bt[128], w[32]; int at = 0, len, cap = 0;
    if (!f) { fprintf(stderr, "no script %s\n", path); return; }
    while (fgets(l, sizeof l, f)) {
        if (!strncmp(l, "@game", 5)) { two_halves = 1; nscr = 0; at = 0; continue; }
        if (*l == '#' || sscanf(l, "%31s %127s %d", w, bt, &len) != 3) continue;
        at = *w == '+' ? at + atoi(w + 1) : atoi(w);
        if (nscr == cap) scr = realloc(scr, (cap = cap * 2 + 64) * sizeof *scr);
        scr[nscr].at = at; scr[nscr].len = len; scr[nscr].b = 0;
        for (char *t = strtok(bt, "+"); t; t = strtok(NULL, "+")) for (unsigned i = 0; i < 16; i++) if (!strcmp(t, names[i].n)) scr[nscr].b |= names[i].b;
        nscr++;
    }
    fclose(f);
}
static int shot_now(void)
{
    const char *p = getenv("CVX_SHOT_AT"); int a, b, s;
    if (two_halves && !in_game) return 0;
    while (p && *p) {
        char *e; a = b = strtol(p, &e, 10); s = 1;
        if (*e == '-') { b = strtol(e + 1, &e, 10); if (*e == '/') s = strtol(e + 1, &e, 10); }
        if (host_frame >= a && host_frame <= b && (host_frame - a) % s == 0) return 1;
        p = *e ? e + 1 : e;
    }
    return 0;
}

/* ---- video */
static int vsync;
void host_video(void)
{
    const char *e;
    host_fast = getenv("CVX_FAST") != NULL; shots = getenv("CVX_SHOTS");
    if ((e = getenv("CVX_60"))) cvx_60 = atoi(e);
    if ((e = getenv("CVX_FRAMES"))) last_frame = atoi(e);
    if ((e = getenv("CVX_SCRIPT"))) script(e);
    if ((e = getenv("CVX_DITHER"))) rd_dither = atoi(e);
    if (!getenv("CVX_NOLOG") && (e = getenv("CVX_LOG")) && (flog = fopen(e, "w"))) fprintf(flog, "frame,steps,busy_us,swap_us,draws,tris,verts,sorted,states,uploads,tex_kb,logic_us,draw_us,sorted_us,pictures,two\n"), rec = calloc(LOGMAX, sizeof *rec), rec || (flog = NULL);
    
#ifdef CVX_PINEDRA
    signal(SIGTERM, tell); signal(SIGINT, tell);
#else
    signal(SIGTERM, SIG_DFL);
#endif
    SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER)) { fprintf(stderr, "SDL: %s\n", SDL_GetError()); exit(1); }
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24); SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8); SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    win = SDL_CreateWindow("Code: Veronica X", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, 640, 480, SDL_WINDOW_OPENGL | (getenv("CVX_HIDE") ? SDL_WINDOW_HIDDEN : 0));
    if (!win || !(ctx = SDL_GL_CreateContext(win))) { fprintf(stderr, "video: %s\n", SDL_GetError()); exit(1); }
#ifdef CVX_PINEDRA
    vsync = !host_fast;                                 /* the frame stays two display frames: the swap waits */
#endif
    SDL_GL_SetSwapInterval(vsync ? 2 : 0); SDL_ShowCursor(0);
    files_open(); snd_open(); host_thread(1); next_us = frame_t0 = host_us();
}

static uint64_t mark_t; static int part[3];
void host_mark(int p) { uint64_t n = host_us(); if (mark_t) part[p] += n - mark_t; mark_t = n; }
static int vsync;
static int halves, slow, rest60, settle; static uint64_t mid_wait;
static int asked;
void host_half(int on)
{
    asked = 1;
    if (on == halves) return;
    halves = on; settle = 6;                            /* the frames under way shift by a display frame: no judging yet */
    if (vsync) SDL_GL_SetSwapInterval(on ? 1 : 2);
}
/* Two frames a tick, unless the machine really cannot: when more than a quarter of the frames are late for the better part of a
   second, the game would run slow, so it goes on with one a tick for two seconds. A late frame now and then costs a display frame
   and nothing else; a long wait (a door, a file) does not count. */
int host_can60(void) { if (host_fast || cvx_60 == 2) return 1;     /* CVX_60=2: never one a tick, to measure */
    if (rest60 > 0) { rest60--; return 0; } return 1; }
static void missed(int n)                               /* after each frame of a tick with two: display frames it came late by */
{
    if (!n) { if (slow > 0) slow--; return; }
    if (n > 2) return;
    if ((slow += 3) >= 36) { slow = 0; rest60 = 60; }
}
static int swap(int mid);
/* A tick in which nobody called host_half has one frame: the item screen, the map, the options and the doors stop the main task, and
   cvx_passes() with it. Without this they would go on with one display frame a tick after play at 60 fps. */
int host_swap(void) { if (!asked) host_half(0); asked = 0; return swap(0); }
int host_swap_mid(void) { return swap(1); }
static int swap(int mid)
{
    uint64_t t0 = host_us(), t1, t; int steps = halves ? 1 : 2, period = halves ? 16683 : 33367; SDL_Event ev; static uint64_t rest;
    if (shots && shot_now()) { char n[300]; snprintf(n, sizeof n, "%s/%06d%s.ppm", shots, host_frame, mid ? "m" : ""); rd_shot(n); }
    SDL_GL_SwapWindow(win); t1 = host_us();
    while (SDL_PollEvent(&ev)) if (ev.type == SDL_QUIT) host_quit(0);
#ifdef CVX_PINEDRA
    if (told) host_quit(0);
    osd();
#endif
    if (host_fast) { if (halves && mid) snd_step(16683); else snd_step(halves ? 33367 - 16683 : 33367); files_pump(); }
    else if (vsync) {
        /* the swap may come back early or late by a queued frame; only a lasting delay is a missed frame */
        next_us += period; t = host_us();
        if (settle > 0) { settle--; next_us = t; }
        else if (halves) {
            int n = t > next_us + 8000 ? (t - next_us + 8683) / 16683 : 0;
            missed(n); steps += n; next_us += (uint64_t)n * 16683; if (steps > 8) { steps = 8; next_us = t; }
            if (t + 8000 < next_us) next_us = t;
        }
        else if (t > next_us + 25000) { int n = (t - next_us) / 16683; steps += n; next_us += (uint64_t)n * 16683; if (steps > 8) { steps = 8; next_us = t; } }
        else if (t + 50000 < next_us) next_us = t;
    }
    else {
        /* two display frames of 1/59.94 s; a late frame counts the ones it missed */
        next_us += period; t = host_us();
        if (t < next_us) { while ((t = host_us()) < next_us) if (next_us - t > 1500) SDL_Delay((next_us - t - 1000) / 1000); else SDL_Delay(0); }
        else { rest += t - next_us; if (halves) missed(rest / 16683); steps += rest / 16683; rest %= 16683; if (steps > 8) steps = 8; next_us = t; }
    }
    if (mid) { pictures++; mark_t = host_us(); mid_wait += mark_t - t0; return steps; }
    pictures++;
    if (flog && nrec < LOGMAX) {
        int r[LOGCOLS] = { host_frame, steps, (int)(t0 - frame_t0 - mid_wait), (int)(t1 - t0), rd_stat.draws, rd_stat.tris, rd_stat.verts, rd_stat.sorted, rd_stat.states, rd_stat.uploads, rd_stat.tex_bytes / 1024, part[0], part[1], part[2], (int)pictures, halves != 0 | cvx_view << 1 };
        memcpy(rec[nrec++], r, sizeof r);
    }
    host_frame++;
    if (two_halves && !in_game) { if (host_frame == 4000) { fprintf(stderr, "the title never led to a game\n"); host_quit(3); } }
    else if (host_frame == last_frame) host_quit(0);
    part[0] = part[1] = part[2] = 0; mid_wait = 0;
    frame_t0 = mark_t = host_us();
    return steps;
}

/* ---- pads */
static unsigned keys(void)
{
    const Uint8 *k = SDL_GetKeyboardState(NULL); unsigned b = 0;
    static const struct { int k; unsigned b; } m[] = { { SDL_SCANCODE_UP, 0x1000 }, { SDL_SCANCODE_RIGHT, 0x2000 }, { SDL_SCANCODE_DOWN, 0x4000 }, { SDL_SCANCODE_LEFT, 0x8000 },
        { SDL_SCANCODE_RETURN, 0x800 }, { SDL_SCANCODE_BACKSPACE, 0x100 }, { SDL_SCANCODE_Z, 0x40 }, { SDL_SCANCODE_X, 0x20 }, { SDL_SCANCODE_A, 0x80 }, { SDL_SCANCODE_S, 0x10 },
        { SDL_SCANCODE_Q, 4 }, { SDL_SCANCODE_W, 8 }, { SDL_SCANCODE_1, 1 }, { SDL_SCANCODE_2, 2 } };
    for (unsigned i = 0; i < sizeof m / sizeof *m; i++) if (k[m[i].k]) b |= m[i].b;
    return b;
}
static void find_pads(void)
{
    static int wait; if (wait-- > 0) return; wait = 30;
    for (int p = 0; p < 2; p++) if (pad[p] && !SDL_GameControllerGetAttached(pad[p])) { SDL_GameControllerClose(pad[p]); pad[p] = NULL; }
    for (int i = 0, p = 0; i < SDL_NumJoysticks() && p < 2; i++) if (SDL_IsGameController(i)) { if (!pad[p]) pad[p] = SDL_GameControllerOpen(i); p++; }
}
int host_pad_here(int p) { return p == 0; }
unsigned host_pad(int p, int *lx, int *ly, int *rx, int *ry)
{
    unsigned b = 0; SDL_GameController *c;
    *lx = *ly = *rx = *ry = 128;
    if (p) return 0;
    if (two_halves && !in_game) b |= host_frame % 90 < 3 ? 0x800 : host_frame % 90 >= 60 && host_frame % 90 < 63 ? 0x4000 : 0;
    else for (int i = 0; i < nscr; i++) if (host_frame >= scr[i].at && host_frame < scr[i].at + scr[i].len) b |= scr[i].b;
#ifdef CVX_RECORD
    if (in_game || !two_halves) { extern unsigned record_bot(void); b |= record_bot(); }
#endif
    if (host_fast) return b;
    find_pads(); b |= keys(); c = pad[0];
    if (c) {
        static const unsigned m[] = { [SDL_CONTROLLER_BUTTON_A] = 0x40, [SDL_CONTROLLER_BUTTON_B] = 0x20, [SDL_CONTROLLER_BUTTON_X] = 0x80, [SDL_CONTROLLER_BUTTON_Y] = 0x10,
            [SDL_CONTROLLER_BUTTON_BACK] = 0x100, [SDL_CONTROLLER_BUTTON_START] = 0x800, [SDL_CONTROLLER_BUTTON_LEFTSTICK] = 0x200, [SDL_CONTROLLER_BUTTON_RIGHTSTICK] = 0x400,
            [SDL_CONTROLLER_BUTTON_LEFTSHOULDER] = 4, [SDL_CONTROLLER_BUTTON_RIGHTSHOULDER] = 8, [SDL_CONTROLLER_BUTTON_DPAD_UP] = 0x1000, [SDL_CONTROLLER_BUTTON_DPAD_DOWN] = 0x4000,
            [SDL_CONTROLLER_BUTTON_DPAD_LEFT] = 0x8000, [SDL_CONTROLLER_BUTTON_DPAD_RIGHT] = 0x2000 };
        for (unsigned i = 0; i < sizeof m / sizeof *m; i++) if (m[i] && SDL_GameControllerGetButton(c, i)) b |= m[i];
        if (SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_TRIGGERLEFT) > 8000) b |= 1;
        if (SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_TRIGGERRIGHT) > 8000) b |= 2;
        *lx = (SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_LEFTX) >> 8) + 128; *ly = (SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_LEFTY) >> 8) + 128;
        *rx = (SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_RIGHTX) >> 8) + 128; *ry = (SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_RIGHTY) >> 8) + 128;
    }
    return b;
}
void host_rumble(int p, int s, int big)
{
    static int now; int v = big << 8 | (s ? 255 : 0);
    if (p || v == now || !pad[0]) return;
    now = v; SDL_GameControllerRumble(pad[0], big * 257, s ? 40000 : 0, 1000);
}
