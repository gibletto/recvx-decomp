/* ADX streaming (music and voices) behind the ADXT_* API. Decoded ahead on the disc thread, resampled in the mixer.
   ADX: 4-bit samples in blocks of 32 with a 2-tap predictor. */
#include "../../../ps2/veronica/prog/types.h"
#include <SDL.h>
#include "snd.h"
#include "../sys/files.h"
#include "../sys/host.h"

#define RING 32768                                      /* samples a channel: 0.7 s at 48 kHz */
#define NST 8
typedef struct {
    struct _adx_talk pub; int used;
    volatile int stat, gen; DiscFile f;         /* stat: 0 stop, 1 header, 2 filling, 3 playing, 4 all decoded, 5 end */
    int nch, rate, total, pos, data, c1, c2, h[2][2];   /* pos: next sample to decode */
    int loop, ls, le, lb;                               /* from sample ls to le again, whose block starts at byte lb */
    int at;                                             /* file offset of the next block */
    int16_t *ring; volatile unsigned w, r; float frac;  /* samples ever written and read */
    int played; float vol; int pan[2]; SDL_mutex *m;
} St;
static St st[NST];

static int be16(const uint8_t *p) { return p[0] << 8 | p[1]; }
static int be32(const uint8_t *p) { return p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }

static int header(St *s)
{
    uint8_t h[64]; float a, b, c; int hp;
    if (!files_read(&s->f, 0, 64, h) || be16(h) != 0x8000 || h[5] != 18 || h[6] != 4 || h[7] < 1 || h[7] > 2) return 0;
    s->data = be16(h + 2) + 4; s->nch = h[7]; s->rate = be32(h + 8); s->total = be32(h + 12); hp = be16(h + 16);
    if (s->rate < 1000 || s->rate > 96000) return 0;
    a = 1.41421356f - cosf(6.28318531f * hp / s->rate); b = 0.41421356f; c = (a - sqrtf((a + b) * (a - b))) / b;
    s->c1 = c * 8192; s->c2 = -c * c * 4096;
    const uint8_t *l = h + (h[18] == 4 ? 0x24 : 0x18);
    s->loop = s->data >= 0x2C && be32(l) == 1; if (s->loop) { s->ls = be32(l + 4); s->lb = be32(l + 8); s->le = be32(l + 12); }
    if (s->loop && (s->le <= s->ls || s->lb < s->data)) s->loop = 0;
    s->at = s->data; s->pos = 0; memset(s->h, 0, sizeof s->h);
    return 1;
}
static void block(St *s, const uint8_t *p, int16_t *o, int ch)
{
    int scale = (be16(p) & 0x1FFF) + 1, a = s->h[ch][0], b = s->h[ch][1];
    for (int i = 0; i < 32; i++) {
        int d = p[2 + (i >> 1)], v; d = i & 1 ? d & 15 : d >> 4; d = (d ^ 8) - 8;
        v = d * scale + ((s->c1 * a + s->c2 * b) >> 12);
        v = v > 32767 ? 32767 : v < -32768 ? -32768 : v;
        b = a; a = v; o[i * 2] = v; if (s->nch == 1) o[i * 2 + 1] = v;
    }
    s->h[ch][0] = a; s->h[ch][1] = b;
}

int adx_service(void)
{
    static uint8_t raw[36 * 128]; static int16_t out[128 * 32 * 2]; int busy = 0;
    for (int i = 0; i < NST; i++) {
        St *s = &st[i]; int gen = s->gen, n, k, end = 0;
        if (!s->used || s->stat < 1 || s->stat > 3) continue;
        if (s->stat == 1) { int ok = header(s); SDL_LockMutex(s->m); if (s->gen == gen) s->stat = ok ? 2 : 5; SDL_UnlockMutex(s->m); busy = 1; continue; }
        if (RING - (s->w - s->r) < 128 * 32) continue;
        int lim = s->loop ? s->le : s->total;
        n = (lim - s->pos + 31) / 32; if (n > 128) n = 128;
        if (n > 0) {
            files_read(&s->f, s->at, n * 18 * s->nch, raw);
            for (k = 0; k < n; k++) for (int c = 0; c < s->nch; c++) block(s, raw + (k * s->nch + c) * 18, out + k * 64 + c, c);
            s->at += n * 18 * s->nch;
            k = n * 32; if (s->pos + k > lim) k = lim - s->pos;
            s->pos += k;
        } else k = 0;
        if (s->pos >= lim) { if (s->loop) { s->pos = s->ls; s->at = s->lb; } else end = 1; }
        SDL_LockMutex(s->m);
        if (s->gen == gen) {
            for (n = 0; n < k; n++) { unsigned w = (s->w + n) % RING; s->ring[w * 2] = out[n * 2]; s->ring[w * 2 + 1] = out[n * 2 + 1]; }
            s->w += k;
            if (end) s->stat = 4; else if (s->stat == 2 && s->w >= 8192) s->stat = 3;
        }
        SDL_UnlockMutex(s->m); busy = 1;
    }
    return busy;
}

void adx_mix(float *lr, int n)
{
    for (int i = 0; i < NST; i++) {
        St *s = &st[i];
        if (!s->used || (s->stat != 3 && s->stat != 4)) continue;
        SDL_LockMutex(s->m);
        if (s->stat == 3 || s->stat == 4) {
            float step = (float)s->rate / SND_HZ, f = s->frac, v = s->vol; unsigned r = s->r, r0 = r; int k;
            for (k = 0; k < n; k++) {
                if (s->w - r < 2) break;
                const int16_t *a = s->ring + r % RING * 2, *b = s->ring + (r + 1) % RING * 2;
                lr[k * 2] += (a[0] + (b[0] - a[0]) * f) * v; lr[k * 2 + 1] += (a[1] + (b[1] - a[1]) * f) * v;
                f += step; r += (int)f; f -= (int)f;
            }
            if ((int)(s->w - r) < 0) r = s->w;
            s->frac = f; s->r = r; s->played += r - r0;
            if (k < n && s->stat == 4) s->stat = 5;
        }
        SDL_UnlockMutex(s->m);
    }
}

/* ---- the calls */
#define S(h) ((St *)(h))
void ADXT_Init(void) {}
void ADXT_Finish(void) { for (int i = 0; i < NST; i++) if (st[i].used) ADXT_Stop((ADXT)&st[i]); }
void ADXT_SetupHostFs(void *p) {}
void ADXT_SetupDvdFs(void *p) {}
void ADXPS2_SetupThrd(void *p) {}
void ADXT_SetNumRetry(Sint32 n) {}
ADXT ADXT_Create(Sint32 nch, void *work, Sint32 size)
{
    for (int i = 0; i < NST; i++) if (!st[i].used) {
        St *s = &st[i]; int16_t *r = s->ring; SDL_mutex *m = s->m;
        memset(s, 0, sizeof *s); s->ring = r ? r : calloc(RING, 4); s->m = m ? m : SDL_CreateMutex(); s->vol = 1; s->pub.used = 1; s->used = 1;
        return (ADXT)s;
    }
    return NULL;
}
void ADXT_Stop(ADXT h) { St *s = S(h); SDL_LockMutex(s->m); s->gen++; s->stat = 0; s->w = s->r = 0; SDL_UnlockMutex(s->m); }
void ADXT_Destroy(ADXT h) { ADXT_Stop(h); S(h)->pub.used = 0; S(h)->used = 0; }
void ADXT_StartAfs(ADXT h, Sint32 p, Sint32 id)
{
    St *s = S(h); DiscFile f; int ok = files_afs(p, id, &f);
    SDL_LockMutex(s->m); s->gen++; s->f = f; s->w = s->r = 0; s->frac = 0; s->played = 0; s->stat = ok ? 1 : 5; SDL_UnlockMutex(s->m);
    if (!ok) fprintf(stderr, "stream %d:%d isn't there\n", p, id);
    files_kick();
}
Sint32 ADXT_GetStat(ADXT h) { return h ? S(h)->stat : 0; }
void ADXT_GetTime(ADXT h, Sint32 *n, Sint32 *rate) { St *s = S(h); *n = s->stat >= 3 ? s->played : 0; *rate = s->rate ? s->rate : SND_HZ; }
void ADXT_SetOutVol(ADXT h, Sint32 v) { S(h)->vol = v <= -960 ? 0 : v >= 0 ? 1 : powf(10.0f, v / 200.0f); }
void ADXT_SetSvrFreq(ADXT h, Sint32 f) {}
void ADXT_SetReloadSct(ADXT h, Sint32 n) {}
void ADXT_SetAutoRcvr(ADXT h, Sint32 n) {}
void ADXT_SetOutputMono(Sint32 on) { snd_mono = on; }
