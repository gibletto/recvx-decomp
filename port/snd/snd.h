/* Sound output: 48 kHz stereo float. */
#ifndef CVX_SND_H
#define CVX_SND_H
#include <stdint.h>
#define SND_HZ 48000
void snd_open(void);
void snd_mix(float *lr, int frames);        /* all sources */
void snd_step(int us);                      /* without a device: the time that passed is mixed (and written, CVX_WAV) */
extern int snd_mono;
void adx_mix(float *lr, int frames);
int adx_service(void);                      /* on the disc thread: tops up the streams; 1 if one was hungry */
void synth_mix(float *lr, int frames);
void movie_mix(float *lr, int frames);
#endif
