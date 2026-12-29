/* PSS demuxer: file data in, MPEG-2 pictures and PCM audio out. */
#include "pss.h"
#include "mpeg2.h"
#include <stdlib.h>
#include <string.h>

enum { PIECE = 32768, IN = PIECE + 65536 + 32, ES = 1024 * 1024, PCM = 65536 * 2 };     /* PCM: 2.7 s of frames, a power of 2 */

struct Pss {
    int (*read)(void *, uint32_t, uint32_t, void *); void *arg; uint32_t size, off;
    int in_n, ended;
    int es_r, es_w, scan, slices, pic;              /* video: read, written, searched up to; the length of the next picture or 0 */
    int hdr, blk; uint8_t head[40];            /* sound: header bytes, place in a 1024-byte pair of blocks */
    unsigned pcm_r, pcm_w;                          /* frames, counting on */
    uint8_t in[IN], es[ES + M2_PAD];
    int16_t pcm[PCM * 2];
};

Pss *pss_open(int (*read)(void *, uint32_t, uint32_t, void *), void *arg, uint32_t size)
{
    Pss *s = calloc(1, sizeof *s);
    if (s) { s->read = read; s->arg = arg; s->size = size; }
    return s;
}
void pss_close(Pss *s) { free(s); }

/* 512 bytes of the left side, 512 of the right. A frame counts when its right half is there. */
static void sound(Pss *s, const uint8_t *p, int n)
{
    if (n && s->hdr < 40) { int k = 40 - s->hdr < n ? 40 - s->hdr : n; memcpy(s->head + s->hdr, p, k); s->hdr += k; p += k; n -= k; }
    if (s->hdr == 40 && (memcmp(s->head, "SShd", 4) || memcmp(s->head + 32, "SSbd", 4) || s->head[8] != 1 || s->head[16] != 2)) return;    /* not PCM, stereo */
    unsigned w = s->pcm_w;
    while (n > 0) {
        /* packets may cut a sample in two */
        uint8_t *to = (uint8_t *)&s->pcm[((w + (s->blk & 511) / 2) & (PCM - 1)) * 2 + (s->blk >> 9)];
        to[s->blk & 1] = *p++; n--; s->blk++;
        while (n > 1 && !(s->blk & 1) && (s->blk & 511)) {
            memcpy(&s->pcm[((w + (s->blk & 511) / 2) & (PCM - 1)) * 2 + (s->blk >> 9)], p, 2); p += 2; n -= 2; s->blk += 2;
        }
        if (s->blk == 1024) { s->blk = 0; w += 256; }
    }
    __atomic_store_n(&s->pcm_w, w, __ATOMIC_RELEASE);
}

int pss_more(Pss *s)
{
    uint32_t n = s->size - s->off; int i = 0;
    if (s->ended || !n) { s->ended = 1; return -1; }
    if (n > PIECE) n = PIECE;
    /* all of what's in hand could be video, or sound */
    if (s->es_w - s->es_r + s->in_n + n > ES || pss_pcm_all(s) + (s->in_n + n) / 4 + 512 > PCM) return 0;
    if (s->es_w + s->in_n + n > ES) {
        memmove(s->es, s->es + s->es_r, s->es_w - s->es_r); s->scan -= s->es_r; s->es_w -= s->es_r; s->es_r = 0;
    }
    if (!s->read(s->arg, s->off, n, s->in + s->in_n)) { s->ended = 1; return -1; }
    s->off += n; s->in_n += n;
    while (i + 6 <= s->in_n) {
        const uint8_t *p = s->in + i; int left = s->in_n - i, len, h;
        if (p[0] || p[1] || p[2] != 1 || p[3] < 0xB9) { i++; continue; }
        if (p[3] == 0xB9) { i += 4; continue; }
        if (p[3] == 0xBA) { if (left < 14) break; i += 14 + (p[13] & 7); continue; }
        len = 6 + (p[4] << 8 | p[5]);
        if (left < len) break;
        if ((p[3] == 0xE0 || p[3] == 0xBD) && len > 9 && (h = 9 + p[8]) <= len) {
            if (p[3] == 0xE0) { memcpy(s->es + s->es_w, p + h, len - h); s->es_w += len - h; }
            else if (len > h + 4 && p[h] == 0xFF && p[h + 1] == 0xA0) sound(s, p + h + 4, len - h - 4);     /* Sony's PCM, channel 0 */
        }
        i += len;
    }
    if (i > s->in_n) i = s->in_n;
    s->in_n -= i; memmove(s->in, s->in + i, s->in_n);
    if (s->off == s->size) s->ended = 1;
    return 1;
}

/* A picture runs from its headers to the header after its last slice. */
const uint8_t *pss_picture(Pss *s, int *n)
{
    const uint8_t *e = s->es; int i = s->scan;
    for (; !s->pic && i + 4 <= s->es_w; i++) {
        if (e[i + 2] > 1) { i += 2; continue; }
        if (e[i] || e[i + 1] || e[i + 2] != 1) continue;
        if (e[i + 3] >= 1 && e[i + 3] <= 0xAF) s->slices = 1;
        else if (s->slices) { s->pic = i - s->es_r; break; }
        i += 3;
    }
    s->scan = i;
    if (!s->pic && s->ended && s->slices) { s->pic = s->es_w - s->es_r; s->scan = s->es_w; }
    if (!s->pic) return NULL;
    *n = s->pic; return e + s->es_r;
}
void pss_drop(Pss *s) { s->es_r += s->pic; s->pic = s->slices = 0; }

int pss_pcm_all(const Pss *s) { return __atomic_load_n(&s->pcm_w, __ATOMIC_ACQUIRE) - __atomic_load_n(&s->pcm_r, __ATOMIC_ACQUIRE); }
int pss_pcm(Pss *s, const int16_t **at)
{
    int n = pss_pcm_all(s), r = s->pcm_r & (PCM - 1);
    *at = s->pcm + r * 2; return n < PCM - r ? n : PCM - r;
}
void pss_pcm_used(Pss *s, int n) { __atomic_store_n(&s->pcm_r, s->pcm_r + n, __ATOMIC_RELEASE); }
int pss_video_bytes(const Pss *s) { return s->es_w - s->es_r; }
