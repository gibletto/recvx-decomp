#define _GNU_SOURCE
/* Thread setup for MiSTer: game thread on core 0 with real-time priority, everything else on core 1. */
#include "host.h"
#ifdef CVX_PINEDRA
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
void host_thread(int game)
{
    cpu_set_t s; struct sched_param p = { 0 }; const char *e = getenv("CVX_FIFO"); int prio = e ? atoi(e) : 10;
    CPU_ZERO(&s); CPU_SET(game ? 0 : 1, &s);
    if (sched_setaffinity(0, sizeof s, &s)) perror("affinity");
    p.sched_priority = prio;
    if (game && prio > 0 && sched_setscheduler(0, SCHED_FIFO | SCHED_RESET_ON_FORK, &p)) perror("real time");
}
#else
void host_thread(int game) { (void)game; }
#endif
