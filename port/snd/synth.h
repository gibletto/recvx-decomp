/* Sequencer and synth: banks, sequences, sound effects, voices, reverb. */
#ifndef CVX_SYNTH_H
#define CVX_SYNTH_H
#include <stdint.h>
/* Banks: 0 and 4 to 7 hold sound effects (request ports 0 to 4), 1 to 3 instruments and sequences. */
void syn_head(int bank, const uint8_t *d, int n);           /* "HD": programs and samples */
void syn_body(int bank, uint32_t at, const uint8_t *d, int n);  /* a piece of "BD": the samples' data */
void syn_ready(int bank);
void syn_seqs(int bank, const uint8_t *d, int n);           /* "SQ" */
void syn_se(int port, int prog, int ch, int vol, int pan, int pitch);
void syn_se_set(int port, int prog, int ch, int vol, int pan, int pitch);   /* below 0: leave as it is */
void syn_se_stop(int port, int ch);
void syn_se_stop_all(void);
void syn_play(int port, int bank, int vol, int no);
void syn_stop(int port);
void syn_set(int port, int vol, int pan, int bend);
void syn_volume(int v);                                     /* 0 to 0x3FFF */
void syn_mono(int on);
void syn_reverb(int depth);                                 /* 0 to 0x7FFF */
void syn_mix(float *lr, int frames);                        /* adds */
extern uint32_t syn_se_on[6]; extern uint16_t syn_bgm_on;   /* a bit for each busy channel, or port */
extern int syn_bad, syn_voices;                             /* reads refused as out of bounds; voices in the last tick */
/* for the lister */
int syn_programs(int bank), syn_songs(int bank), syn_ticks(int prog_port, int prog);
/* given by the user of this file: commands and the mixer are on different threads */
void syn_lock(void), syn_unlock(void);
#endif
