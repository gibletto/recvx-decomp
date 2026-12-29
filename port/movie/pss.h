/* PSS demuxer: MPEG program stream with video on E0 and 16-bit PCM in private stream 1. */
#ifndef CVX_PSS_H
#define CVX_PSS_H
#include <stdint.h>

typedef struct Pss Pss;
/* read gives n bytes from off, 0 behind the end; it returns 0 on an error */
Pss *pss_open(int (*read)(void *arg, uint32_t off, uint32_t n, void *to), void *arg, uint32_t size);
void pss_close(Pss *s);
int pss_more(Pss *s);               /* reads one piece: 1 done, 0 no room now, -1 the file is all read */
const uint8_t *pss_picture(Pss *s, int *n);     /* the next whole picture's data, NULL if it isn't there yet */
void pss_drop(Pss *s);              /* done with that picture */

/* Sound, 48 kHz stereo, for one reader on another thread. */
int pss_pcm(Pss *s, const int16_t **at);        /* frames that can be read at *at now, up to the ring's end */
int pss_pcm_all(const Pss *s);                  /* frames there are in all */
void pss_pcm_used(Pss *s, int frames);
int pss_video_bytes(const Pss *s);
#endif
