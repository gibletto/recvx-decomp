/* MPEG-2 video decoder: 4:2:0, frame pictures, frame prediction, frame DCT. */
#ifndef CVX_MPEG2_H
#define CVX_MPEG2_H
#include <stdint.h>

typedef struct M2 M2;
typedef struct { const uint8_t *y, *cb, *cr; int w, h, stride; } M2Pic;    /* chroma has half of each */
#define M2_PAD 2048                 /* readable bytes a picture's data needs behind it */

M2 *m2_open(void);
void m2_close(M2 *m);
/* Decodes one picture with the headers before it. 1: *out is the next to show (it stays until the next call),
   0: nothing to show yet, 2: the next to show was left out (skip_b), -1: not a stream we can play. */
int m2_picture(M2 *m, const uint8_t *data, int n, int skip_b, M2Pic *out);
int m2_flush(M2 *m, M2Pic *out);    /* after the last picture: 1 if one was still held back */
int m2_errors(const M2 *m);         /* damaged slices so far */
void m2_rgba(const M2Pic *p, uint8_t *out);     /* w * 4 bytes a line */
#endif
