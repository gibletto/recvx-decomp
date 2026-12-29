/* Window, timing and input. */
#ifndef CVX_HOST_H
#define CVX_HOST_H
#include <stdint.h>
void host_video(void);
int host_swap(void);
int host_swap_mid(void);            /* the same for a frame between two ticks */
void host_half(int on);             /* this tick has two frames: a display frame each */
int host_can60(void);               /* no: the machine was too slow for it just now */
void host_mark(int part);       /* the time since the last mark goes to the log: 0 logic, 1 drawing, 2 sorted pieces and the last batch */
                                    /* shows the frame, keeps 30 fps; returns the 60 Hz ticks passed since the last call */
uint64_t host_us(void);
unsigned host_pad(int port, int *lx, int *ly, int *rx, int *ry);    /* pressed buttons as the console's pad gives them */
int host_pad_here(int port);
void host_rumble(int port, int small, int big);
void host_thread(int game);         /* puts the calling thread on its core: the game's, or the other one */
void host_quit(int code);
void host_close(void);
void host_mark_game(void);          /* a new game starts (tests time from here) */
extern int host_frame, host_fast;            /* frames shown; CVX_FAST=1: no waiting, sound and disc in step, for tests */
#endif
