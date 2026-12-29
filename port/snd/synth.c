/* Sequencer and synth. Replaces TSNDDRV.IRX (MODMIDI, MODHSYN) and the SPU2 features it uses. Runs at 240 Hz.
   Not implemented, unused by the game: LFOs, velocity curves, crossfades, voice groups, noise. */
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "synth.h"
#ifdef __ARM_NEON
#include <arm_neon.h>
#endif

#define TICK 200                                        /* samples at 48 kHz */
#define PART 40                                         /* envelopes and volumes are straight lines this long */
#define RAM (2 << 20)
#define NV 48
#define FAST __attribute__((optimize("O3", "fast-math")))    /* for loops worth NEON: it may reorder floats */
enum { OFF, WAIT, ATTACK, DECAY, SUSTAIN, RELEASE };

static const uint32_t base[8] = { 0x20000, 0x2E400, 0x43C00, 0xDD400, 0x116400, 0x135400, 0x162400, 0x1D9C00 };
typedef struct { uint8_t d[16384]; int n; } Data;
static Data hd[8], sq[8];
static struct { uint16_t len; uint8_t loop, note; } sei[8][128]; static int semax[8]; static uint8_t loaded[8], songs[8];

/* Samples are decoded when they arrive: 28 for each block of 16 bytes. */
static int16_t *pcm; static uint8_t flag[RAM / 16]; static int hist[2]; static uint32_t next = ~0u;

typedef struct { uint8_t vol, pan, prog, has; int bend; } Chan;     /* vol: 0 to 128 */
typedef struct {
    uint8_t state, port, ch, note, wet, loop, still; int8_t pan, cpan;   /* cpan: the channel's, or the song's */
    int vol, bend, up, down, cents, tuned, rate, step;         /* cents: 128 to a semitone, from the sample's own pitch */
    uint32_t at, fr, end, back;                         /* in decoded samples; fr has 12 bits */
    float env, up1, dec, sus, rel, susl; int uplin, reldown, susup; float l, r, tl, tr;
} Voice;
static Voice vo[NV];
static struct { Chan c[16]; int bank; } port[16];
static struct {
    int on, pan, bend, setvol, panned, bent, vol; const uint8_t *p, *e; uint8_t run, nodelta, param, value, chvol[16]; uint16_t used;
    uint32_t div, tempo, tick, now, when, rest; struct { uint8_t id, left, run; const uint8_t *p; uint32_t when; } lp[8];
} so[10];
static struct { uint8_t on, kill, start, prog, vol, pan, cvol, cpan, cbend; uint16_t pitch, left; } tq[6][16];
uint32_t syn_se_on[6]; uint16_t syn_bgm_on; int syn_bad, syn_voices;
static int mono, depth; static float master = 1;

/* ---- banks */
static int u16(const uint8_t *p) { return p[0] | p[1] << 8; }
static uint32_t u32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static const uint8_t *in(const Data *b, uint32_t o, uint32_t n)
{
    if (o > (uint32_t)b->n || n > b->n - o) { syn_bad++; return NULL; }
    return b->d + o;
}
/* Item i of the table whose offset is at field: programs 0x24, sample sets 0x28, samples 0x2C, waves 0x30. NULL if there is none. */
static const uint8_t *item(const Data *b, uint32_t field, uint32_t i, uint32_t need, uint32_t *off)
{
    const uint8_t *p = in(b, field, 4), *q; uint32_t t, o;
    if (!p || (t = u32(p)) == ~0u || !(q = in(b, t, 16)) || i > u32(q + 12) || !(q = in(b, t + 16 + i * 4, 4)) || (o = u32(q)) == ~0u) return NULL;
    if (off) *off = t + o;
    return o < 65536 ? in(b, t + o, need) : NULL;
}
static int count(const Data *b, uint32_t field)
{
    const uint8_t *p = in(b, field, 4); uint32_t t;
    if (!p || (t = u32(p)) == ~0u || !(p = in(b, t, 16)) || u32(p + 12) > 1023) return 0;
    return u32(p + 12) + 1;
}
static int is_se(int b) { return b == 0 || b >= 4; }

static void quiet(int p, int ch)                        /* at once, but without a click */
{
    for (int i = 0; i < NV; i++) if (vo[i].state && vo[i].port == p && vo[i].ch == ch) { vo[i].state = vo[i].state == WAIT ? OFF : RELEASE; vo[i].reldown = 0; vo[i].rel = 0; }
}
static void release(Voice *v) { v->state = v->state == WAIT ? OFF : RELEASE; }
static void song_off(int p)
{
    for (int i = 0; i < NV; i++) if (vo[i].state && vo[i].state != RELEASE && vo[i].port == p && so[p].used >> vo[i].ch & 1) release(&vo[i]);
    so[p].on = so[p].bent = so[p].panned = 0; so[p].used = 0; syn_bgm_on &= ~(1 << p);
}

static int16_t bell[256][4];
static void start(void)
{
    for (int i = 0; i < 256; i++) {                     /* the chip's 4-point filter: a bell, so sounds lose some treble as they did there */
        float g[4], s = 0;
        for (int k = 0; k < 4; k++) { float x = k - 1 - i / 256.0f; g[k] = expf(-x * x / 0.639f); s += g[k]; }
        for (int k = 0; k < 4; k++) bell[i][k] = g[k] / s * 32600;
    }
    for (int p = 0; p < 16; p++) for (int c = 0; c < 16; c++) port[p].c[c].vol = 128;
}
void syn_head(int b, const uint8_t *d, int n)
{
    if (!bell[0][1]) start();
    if (b < 0 || b > 7 || n < 0) return;
    if (n > (int)sizeof hd->d) { syn_bad++; n = sizeof hd->d; }
    syn_lock();
    loaded[b] = 0;
    if (is_se(b)) { int p = b ? b - 3 : 0; for (int c = 0; c < 16; c++) { if (tq[p][c].on) quiet(10 + p, c); tq[p][c].on = 0; } syn_se_on[p] = 0; }
    else for (int p = 0; p < 10; p++) if (so[p].on && port[p].bank == b) song_off(p);
    memcpy(hd[b].d, d, n); hd[b].n = n;
    if (is_se(b)) {
        /* An effect lasts as long as its wave, unless that loops: the driver counts, it doesn't ask the chip. */
        int waves = count(&hd[b], 0x30); const uint8_t *h = in(&hd[b], 0x20, 4); uint32_t body = h ? u32(h) : 0;
        semax[b] = count(&hd[b], 0x24) - 1;
        for (int i = 0; i <= semax[b] && i < 128; i++) {
            uint32_t o, w; const uint8_t *p = item(&hd[b], 0x24, i, 36, &o), *s, *a, *z, *m;
            sei[b][i].len = 0x60; sei[b][i].loop = 0; sei[b][i].note = 0;      /* what the driver gives to missing ones */
            if (!p || !p[4] || !(s = in(&hd[b], o + u32(p), 20)) || (w = u16(s)) >= (uint32_t)waves) continue;
            if (!(a = item(&hd[b], 0x30, w, 8, NULL)) || !(m = item(&hd[b], 0x2C, w, 42, NULL)) || !u16(a + 4)) continue;
            z = w + 1 < (uint32_t)waves ? item(&hd[b], 0x30, w + 1, 8, NULL) : NULL;
            sei[b][i].len = (((z ? u32(z) : body) - u32(a)) * 420u / u16(a + 4)) * 16 + 0x70;
            sei[b][i].loop = a[6]; sei[b][i].note = m[11];
        }
    }
    syn_unlock();
}

void syn_body(int b, uint32_t at, const uint8_t *d, int n)
{
    static const int f0[16] = { 0, 60, 115, 98, 122 }, f1[16] = { 0, 0, -52, -55, -60 };
    if (b < 0 || b > 7 || at >= RAM || n < 0) { syn_bad++; return; }
    at += base[b]; if (at + n > RAM) { syn_bad++; n = at < RAM ? RAM - at : 0; }
    uint32_t k = at / 16, e = k + n / 16; int h0 = hist[0], h1 = hist[1];
    if (!pcm && !(pcm = calloc(RAM / 16 * 28 + 8, 2))) return;
    if (k != next) h0 = h1 = 0;
    for (; k < e; k++, d += 16) {
        int16_t *o = pcm + k * 28; int s = d[0] & 15, a = f0[d[0] >> 4], c = f1[d[0] >> 4];
        if (s > 12) s = 9;
        for (int i = 0; i < 28; i++) {
            int x = d[2 + (i >> 1)]; x = i & 1 ? x >> 4 : x & 15;
            x = ((int16_t)(x << 12) >> s) + ((h0 * a + h1 * c + 32) >> 6);
            x = x > 32767 ? 32767 : x < -32768 ? -32768 : x; h1 = h0; h0 = x; o[i] = x;
        }
        flag[k] = d[1]; if (d[1] & 1) h0 = h1 = 0;      /* a new sound follows */
    }
    hist[0] = h0; hist[1] = h1; next = k;
}
void syn_ready(int b) { if (b >= 0 && b < 8) loaded[b] = 1; }

void syn_seqs(int b, const uint8_t *d, int n)
{
    if (b < 0 || b > 7 || n < 0) return;
    if (n > (int)sizeof sq->d) { syn_bad++; n = sizeof sq->d; }
    syn_lock();
    for (int p = 0; p < 10; p++) if (so[p].on && port[p].bank == b) song_off(p);
    memcpy(sq[b].d, d, n); sq[b].n = n; songs[b] = 1;
    syn_unlock();
}
int syn_programs(int b) { return count(&hd[b], 0x24); }
int syn_songs(int b) { return count(&sq[b], 0x24); }
int syn_ticks(int p, int i) { int b = p ? p + 3 : 0; return i < 0 || i > semax[b] || i > 127 || sei[b][i].loop ? -1 : sei[b][i].len / 16; }

/* ---- voices */
static float rate(int sh, int st) { return sh < 11 ? st << (11 - sh) : (float)st / (1 << (sh - 11)); }     /* envelope units a sample */
static float fall(int sh) { float k = rate(sh, 8) / 32768; return k < 1 ? powf(1 - k, PART) : 0; }
static void adsr(Voice *v, int a, int b)
{
    v->up1 = rate(a >> 10 & 31, 7 - (a >> 8 & 3)); v->uplin = !(a >> 15);
    v->dec = fall(a >> 4 & 15); v->susl = ((a & 15) + 1) * 2048; if (v->susl > 32767) v->susl = 32767;
    v->sus = (b >> 6 & 127) == 127 ? 0 : rate(b >> 8 & 31, (b >> 14 & 1 ? 8 : 7) - (b >> 6 & 3)) * PART;
    v->susup = !(b >> 14 & 1); if (b >> 15 && b >> 14 & 1) { v->sus = v->sus / 32768; v->susup = -1; }
    v->reldown = !(b >> 5 & 1); v->rel = v->reldown ? rate(b & 31, 8) * PART : fall(b & 31);
}
static float envelope(Voice *v)                         /* the level PART samples on */
{
    float e = v->env;
    switch (v->state) {
    case ATTACK: {
        float u = v->up1 * PART; if (!v->uplin && e >= 0x6000) u /= 4;
        e += u; if (e >= 32767) { e = 32767; v->state = DECAY; }
        break; }
    case DECAY: e *= v->dec; if (e <= v->susl) { e = v->susl; v->state = SUSTAIN; } if (v->env < e) e = v->env; break;
    case SUSTAIN: if (v->susup > 0) e += v->sus; else if (v->susup < 0) e -= e * v->sus; else e -= v->sus; break;
    case RELEASE: if (v->reldown) e -= v->rel; else e *= v->rel; if (e < 8) e = 0; break;
    }
    return v->env = e < 0 ? 0 : e > 32767 ? 32767 : e;
}
static Voice *grab(int attr)
{
    int n[2] = { 0, 0 }, c; Voice *best = NULL;
    for (int i = 0; i < NV; i++) n[i / 24] += !vo[i].state;
    c = (attr & 0x30) == 0x10 ? 0 : (attr & 0x30) == 0x20 ? 1 : n[0] < n[1];       /* the chip's two halves */
    for (int i = c * 24; i < c * 24 + 24; i++) if (!vo[i].state) return &vo[i];
    /* all busy: one that is fading, else a held one; the quietest. All sounds have the same priority. */
    for (int i = 0; i < NV; i++) {
        Voice *v = &vo[i];
        if (((attr & 0x30) && !(attr & 0x10 << i / 24)) || v->state == WAIT) continue;
        if (!best || (v->state == RELEASE) > (best->state == RELEASE) || ((v->state == RELEASE) == (best->state == RELEASE) && v->env < best->env)) best = v;
    }
    return best;
}
static void note_off(int p, int ch, int note)
{
    for (int i = 0; i < NV; i++) if (vo[i].state && vo[i].state != RELEASE && vo[i].port == p && vo[i].ch == ch && vo[i].note == note) release(&vo[i]);
}
static void note_on(int p, int ch, int note, int vel)
{
    Chan *c = &port[p].c[ch]; Data *b = &hd[port[p].bank]; uint32_t o, k; const uint8_t *g, *s, *t, *m, *w;
    if (!c->has || !(g = item(b, 0x24, c->prog, 36, &o))) return;
    for (int i = 0; i < g[4]; i++) {
        if (!(s = in(b, o + u32(g) + i * 20, 20))) return;
        if (note < (s[2] & 127) || note > (s[4] & 127) || !(t = item(b, 0x28, u16(s), 6, NULL))) continue;
        if (vel < t[1] || vel > t[2] || !t[3]) continue;
        if (!(m = item(b, 0x2C, u16(t + 4), 42, NULL)) || vel < (m[2] & 127) || vel > (m[4] & 127)) continue;
        if (!(w = item(b, 0x30, u16(m), 8, NULL)) || u32(w) == ~0u) continue;
        int x; Voice *v = grab(m[0x29]);
        if (!v || !pcm) continue;
        k = (base[port[p].bank] + u32(w)) / 16; if (k >= RAM / 16) { syn_bad++; continue; }
        memset(v, 0, sizeof *v); v->state = WAIT; v->port = p; v->ch = ch; v->note = note; v->wet = (m[0x29] & 12) != 0;
        v->vol = (vel * g[6] * s[16] * m[16]) >> 14;
        x = g[7] + s[17] + m[13] - 128; v->pan = (x < 0 ? 0 : x > 127 ? 127 : x) - 64;
        v->up = u16(s + 8); v->down = u16(s + 6); v->rate = u16(w + 4);
        v->cents = (note + (int8_t)g[8] + (int8_t)s[18] - m[11]) * 128 + (int8_t)g[9] + (int8_t)s[19] + (int8_t)m[12];
        adsr(v, u16(m + 0x12), u16(m + 0x14));
        v->at = v->back = k * 28;
        for (; k < RAM / 16 - 1 && !(flag[k] & 1); k++) if (flag[k] & 4) v->back = k * 28;
        if (flag[k] & 4) v->back = k * 28;
        v->loop = flag[k] >> 1 & 1; v->end = k * 28 + 28;
    }
}
static int bend(const Voice *v, int b) { return b * (b < 0 ? v->down : v->up) / 8192; }
static int side(int pan) { return pan > 63 ? 63 : pan < -63 ? -63 : pan; }

static void chan_vol(int p, int ch, int v) { port[p].c[ch].vol = (v & 127) * 128 / 127; }
static void chan_pan(int p, int ch, int v)
{
    v = side(v - 64); if ((int8_t)port[p].c[ch].pan == v) return;
    port[p].c[ch].pan = v; for (int i = 0; i < NV; i++) if (vo[i].state && vo[i].port == p && vo[i].ch == ch) vo[i].cpan = v;
}
static void chan_bend(int p, int ch, int b)
{
    if (port[p].c[ch].bend == b) return;
    port[p].c[ch].bend = b; for (int i = 0; i < NV; i++) if (vo[i].state && vo[i].port == p && vo[i].ch == ch) vo[i].bend = bend(&vo[i], b);
}

static void voices(void)
{
    int n = 0;
    for (int i = 0; i < NV; i++) {
        Voice *v = &vo[i]; Chan *c; int p, l = 128, r = 128, x;
        if (!v->state) continue;
        c = &port[v->port].c[v->ch]; n++;
        if (v->state == WAIT) { v->state = ATTACK; v->env = 0; v->cpan = c->pan; v->bend = bend(v, c->bend); v->tuned = 1 << 30; v->tl = -1; }
        x = v->vol * c->vol >> 7;
        if (!mono) { p = v->pan + v->cpan; if (p > 0) l = p > 62 ? 0 : (63 - p) * 128 / 63; else if (p < 0) r = p < -62 ? 0 : (63 + p) * 128 / 63; }
        x = x > 16383 ? 16383 : x;
        float g = master / 16384 / 128; int first = v->tl < 0;
        v->tl = x * l * g; v->tr = x * r * g; if (first) v->l = v->tl, v->r = v->tr;
        if (v->tuned != v->cents + v->bend) {
            v->tuned = v->cents + v->bend;
            v->step = 4096 * (v->rate / 48000.0f) * exp2f(v->tuned / 1536.0f); if (v->step > 0x3FFF) v->step = 0x3FFF;
        }
    }
    syn_voices = n;
}

/* ---- effects */
void syn_se(int p, int prog, int ch, int vol, int pan, int pitch)
{
    int b = p ? p + 3 : 0;
    if (p < 0 || p > 4 || ch < 0 || ch > 15) return;
    syn_lock();
    if (loaded[b] && prog >= 0 && prog <= semax[b] && prog < 128) {
        tq[p][ch].on = tq[p][ch].start = tq[p][ch].cvol = tq[p][ch].cpan = tq[p][ch].cbend = 1; tq[p][ch].kill = 0;
        tq[p][ch].prog = prog; tq[p][ch].vol = vol; tq[p][ch].pan = pan; tq[p][ch].pitch = pitch;
        tq[p][ch].left = sei[b][prog].loop ? 0xFFFF : sei[b][prog].len; syn_se_on[p] |= 1u << ch;
    }
    syn_unlock();
}
void syn_se_set(int p, int prog, int ch, int vol, int pan, int pitch)
{
    if (p < 0 || p > 4 || ch < 0 || ch > 15) return;
    syn_lock();
    if (tq[p][ch].on && tq[p][ch].prog == (prog & 127)) {
        if (vol >= 0) tq[p][ch].vol = vol, tq[p][ch].cvol = 1;
        /* back to the middle isn't passed on: so the driver does it */
        if (pan >= 0) tq[p][ch].pan = pan, tq[p][ch].cpan = pan != 64 || tq[p][ch].start;
        if (pitch >= 0) tq[p][ch].pitch = pitch, tq[p][ch].cbend = pitch != 0x2000 || tq[p][ch].start;
    }
    syn_unlock();
}
void syn_se_stop(int p, int ch) { if (p < 0 || p > 4 || ch < 0 || ch > 15) return; syn_lock(); if (tq[p][ch].on) tq[p][ch].kill = 1; syn_unlock(); }
void syn_se_stop_all(void) { for (int p = 0; p < 5; p++) for (int c = 0; c < 16; c++) syn_se_stop(p, c); }

static void effects(void)
{
    for (int p = 0; p < 5; p++) for (int c = 0; syn_se_on[p] && c < 16; c++) {
        int b = p ? p + 3 : 0, q = 10 + p, d;
        if (!(syn_se_on[p] >> c & 1)) continue;
        if (tq[p][c].kill) { quiet(q, c); tq[p][c].kill = 0; if (!tq[p][c].start) goto done; }
        if (tq[p][c].start) {
            port[q].bank = b; port[q].c[c].prog = tq[p][c].prog; port[q].c[c].has = 1; chan_vol(q, c, 127);
            note_on(q, c, sei[b][tq[p][c].prog].note, 127); tq[p][c].start = 0;
        }
        d = tq[p][c].pitch >> 9;                        /* time runs with the pitch: 16 at its own */
        if (tq[p][c].left != 0xFFFF) tq[p][c].left = tq[p][c].left > d ? tq[p][c].left - d : 0;
        if (!tq[p][c].left) { quiet(q, c); goto done; }
        if (tq[p][c].cvol) chan_vol(q, c, tq[p][c].vol > 127 ? 127 : tq[p][c].vol);
        if (tq[p][c].cpan) chan_pan(q, c, tq[p][c].pan > 127 ? 127 : tq[p][c].pan);
        if (tq[p][c].cbend) chan_bend(q, c, (tq[p][c].pitch > 0x3FFF ? 0x3FFF : tq[p][c].pitch) - 0x2000);
        tq[p][c].cvol = tq[p][c].cpan = tq[p][c].cbend = 0;
        continue;
done:   tq[p][c].on = 0; syn_se_on[p] &= ~(1u << c);
    }
}

/* ---- sequences: MIDI events, where a last byte with its high bit set means the next event has no time before it */
static int get(int p) { if (so[p].p >= so[p].e) { syn_bad++; return -1; } return *so[p].p++; }
static uint32_t var(int p) { uint32_t v = 0; int b; do { if ((b = get(p)) < 0) return 0; v = v << 7 | (b & 127); } while (b & 128); return v; }
static void send_vol(int p, int ch) { int v = so[p].chvol[ch] * 128 * so[p].vol >> 14; chan_vol(p, ch, v > 127 ? 127 : v); }
static void control(int p, int ch, int n, int v)
{
    switch (n) {
    case 7: so[p].chvol[ch] = v; send_vol(p, ch); break;
    case 10: chan_pan(p, ch, v); break;
    case 120: quiet(p, ch); break;
    case 123: for (int i = 0; i < NV; i++) if (vo[i].state && vo[i].state != RELEASE && vo[i].port == p && vo[i].ch == ch) release(&vo[i]); break;
    case 99: so[p].param = v; so[p].value = 255; break;
    case 6:                                             /* 99=0, 6=id: a loop starts here */
        so[p].value = v; if (so[p].param) break;
        for (int pass = 0; pass < 2; pass++) for (int i = 0; i < 8; i++) if (pass ? so[p].lp[i].id == 255 : so[p].lp[i].id == v) {
            so[p].lp[i].id = v; so[p].lp[i].left = 255; so[p].lp[i].run = so[p].run; so[p].lp[i].p = so[p].p; so[p].lp[i].when = so[p].when; return; }
        break;
    case 38:                                            /* 99=1, 6=id, 38=times (0 for ever): back to it */
        if (so[p].param != 1 || so[p].value == 255) break;
        for (int i = 0; i < 8; i++) if (so[p].lp[i].id == so[p].value) {
            if (so[p].lp[i].left == 255) so[p].lp[i].left = v;
            if (v && !so[p].lp[i].left) { so[p].lp[i].left = 255; break; }
            so[p].p = so[p].lp[i].p; so[p].now = so[p].when = so[p].lp[i].when; so[p].run = so[p].lp[i].run;
            if (v) so[p].lp[i].left--;
            break; }
        break;
    }
}
static int events(int p)                                /* those due; 0 when the song is over */
{
    int guard = 0;
    while (so[p].when <= so[p].now) {
        int s = get(p), a = s, v = 0, ch;
        if (s < 0 || ++guard > 2000) return 0;
        if (s & 128) a = get(p); else s = so[p].run;
        if (a < 0 || !s) return 0;
        if (s < 0xF0) {
            so[p].run = s; ch = s & 15; so[p].used |= 1 << ch;
            switch (s >> 4) {
            case 11: if ((v = get(p)) < 0) return 0; break;
            case 9: case 14: case 10: if ((v = get(p)) < 0) return 0; break;
            }
            so[p].nodelta = (a | v) >> 7 & 1;
            switch (s >> 4) {
            case 8: note_off(p, ch, a & 127); break;
            case 9: if (v & 127) note_on(p, ch, a & 127, v & 127); else note_off(p, ch, a & 127); break;
            case 11: control(p, ch, a & 127, v & 127); break;
            case 12: port[p].c[ch].prog = a & 127; port[p].c[ch].has = 1; break;
            case 14: chan_bend(p, ch, (v & 127) * 128 + (a & 127) - 0x2000); break;
            }
        } else {
            uint32_t n;
            so[p].nodelta = 0; if (s != 0xFF) return 0;
            n = var(p); if (a == 0x2F || n > (uint32_t)(so[p].e - so[p].p)) return 0;
            if (a == 0x51 && n == 3) { so[p].tempo = so[p].p[0] << 16 | so[p].p[1] << 8 | so[p].p[2]; so[p].tick = (so[p].tempo << 7) / so[p].div; }
            so[p].p += n;
        }
        if (so[p].nodelta) so[p].nodelta = 0; else so[p].when += var(p);
    }
    return 1;
}
static void sequences(void)
{
    for (int p = 0; p < 10; p++) {
        uint32_t t;
        if (!so[p].on) continue;
        t = so[p].rest + 4167 * 128;                    /* the driver's tick in 1/128 us */
        for (;;) {
            if (!events(p)) { song_off(p); break; }
            if (t < so[p].tick) break;
            t -= so[p].tick ? so[p].tick : 1; so[p].now++;
        }
        so[p].rest = t;
    }
}
/* What the game asked of a song reaches its voices after the tick. The pitch is sent again every tick, and so undoes the
   song's own bends one tick after they come: a slip of the driver (it compares with half the middle) that one hears. */
static void after(void)
{
    for (int p = 0; p < 10; p++) {
        if (!so[p].on) continue;
        if (so[p].setvol) { so[p].setvol = 0; for (int c = 0; c < 16; c++) send_vol(p, c); }
        for (int i = 0; i < NV && (so[p].panned | so[p].bent); i++) if (vo[i].state && vo[i].port == p) {
            if (so[p].panned) vo[i].cpan = side(so[p].pan - 64);
            if (so[p].bent) vo[i].bend = bend(&vo[i], so[p].bend);
        }
    }
}
void syn_play(int p, int b, int vol, int no)
{
    const uint8_t *t, *q; uint32_t o, m;
    if (p < 0 || p > 9 || b < 1 || b > 3 || no < 0) return;
    syn_lock();
    if (!loaded[b] || !songs[b]) goto out;
    if (so[p].on) song_off(p);
    port[p].bank = b;
    /* "SCEISequ" at 16 with the offsets of its song and "Midi" parts, -1 if absent */
    if (!(q = item(&sq[b], 0x24, no, 10, &o))) goto out;
    m = u32(q); if (u16(q + 6) == 1 && m >= 12 && u16(q + 8)) goto out;        /* packed notes: none on the disc */
    if (!(t = in(&sq[b], o + m, 2)) || !u16(q + 4)) goto out;
    so[p].p = t; so[p].e = sq[b].d + sq[b].n; so[p].div = u16(q + 4); so[p].tempo = 500000; so[p].tick = (so[p].tempo << 7) / so[p].div;
    so[p].now = so[p].rest = 0; so[p].run = so[p].nodelta = 0; so[p].param = so[p].value = 255; so[p].used = 0; so[p].vol = vol & 127;
    memset(so[p].chvol, 127, 16); memset(so[p].lp, 255, sizeof so[p].lp);
    so[p].when = var(p); so[p].on = 1; so[p].setvol = 0; syn_bgm_on |= 1 << p;     /* channels keep the volumes they had until the song sets them */
out: syn_unlock();
}
void syn_stop(int p) { if (p < 0 || p > 9) return; syn_lock(); if (so[p].on) song_off(p); syn_unlock(); }
void syn_set(int p, int vol, int pan, int b)
{
    if (p < 0 || p > 9) return;
    syn_lock();
    if (so[p].on) {
        if (so[p].vol != vol) so[p].setvol = 1; so[p].vol = vol; so[p].pan = pan; so[p].panned = pan != 64;
        so[p].bend = b; so[p].bent = b != 0x1000 - 0x2000;
    }
    syn_unlock();
}
void syn_volume(int v) { master = (v > 0x3FFF ? 0x3FFF : v < 0 ? 0 : v) / 16383.0f; }
void syn_mono(int on) { mono = on; }
void syn_reverb(int d) { depth = d < 0 ? 0 : d; }

/* ---- the sound itself */
static void edge(const Voice *v, int32_t *o)            /* where a wave ends or loops */
{
    uint32_t at = v->at, f = v->fr, len = v->end - v->back;
    for (int i = 0; i < PART; i++, f += v->step) {
        int s = 0;
        for (int k = 0; k < 4; k++) {
            uint32_t a = at + (f >> 12) + k;
            if (a >= v->end) { if (!v->loop) continue; a = v->back + (a - v->end) % len; }
            s += pcm[a] * bell[f >> 4 & 255][k];
        }
        o[i] = s;
    }
}
static FAST void ramp(float *restrict lr, const int32_t *restrict t, float l, float r, float dl, float dr)
{
    for (int i = 0; i < PART; i++) { float s = t[i] * (1 / 32768.0f); lr[i * 2] += s * (l + dl * i); lr[i * 2 + 1] += s * (r + dr * i); }
}
static void render(Voice *v, float *lr)
{
    float e0, e1;
    for (int j = 0; j < TICK / PART; j++, lr += PART * 2) {
        int32_t t[PART] __attribute__((aligned(16))); uint32_t f = v->fr, st = v->step, last = (f + st * (PART - 1)) >> 12;
        e0 = v->env; e1 = envelope(v); if (e0 == 0 && v->state != ATTACK) e0 = e1;         /* a hard start */
        if (v->state == RELEASE && e1 == 0 && e0 == 0) { v->state = OFF; return; }
        if (!v->still && (v->l > 0 || v->r > 0 || v->tl > 0 || v->tr > 0)) {
            const int16_t *p = pcm + v->at; 
            float l = v->l * e0 / 32768, r = v->r * e0 / 32768, dl = (v->tl * e1 / 32768 - l) / PART, dr = (v->tr * e1 / 32768 - r) / PART;
            if (v->at + last + 4 > v->end) edge(v, t);
            else {
#ifdef __ARM_NEON
                for (int i = 0; i < PART; i += 4) {
#define TAP(n) vmull_s16(vld1_s16(p + ((f + st * n) >> 12)), vld1_s16(bell[(f + st * n) >> 4 & 255]))
#define SUM(q) vpadd_s32(vget_low_s32(q), vget_high_s32(q))
                    int32x4_t a = TAP(0), b = TAP(1), c = TAP(2), e = TAP(3); f += st * 4;
                    vst1q_s32(t + i, vcombine_s32(vpadd_s32(SUM(a), SUM(b)), vpadd_s32(SUM(c), SUM(e))));
                }
#else
                for (int i = 0; i < PART; i++, f += st) {
                    const int16_t *q = p + (f >> 12), *g = bell[f >> 4 & 255];
                    t[i] = q[0] * g[0] + q[1] * g[1] + q[2] * g[2] + q[3] * g[3];
                }
#endif
            }
            ramp(lr, t, l, r, dl, dr);
        }
        v->l = v->tl; v->r = v->tr; f = v->fr + st * PART; v->at += f >> 12; v->fr = f & 4095;
        if (v->at >= v->end) {
            uint32_t len = v->end - v->back;
            if (!v->loop) { v->state = OFF; return; }
            v->at = v->back + (v->at - v->end) % len;
            if (len == 28 && !v->still) { v->still = 1; for (int i = 0; i < 28; i++) if (pcm[v->back + i]) v->still = 0; }  /* the silence after a sound */
        }
    }
}

/* ---- reverb: the chip's, at its 24 kHz, with the "hall" numbers of LIBSD.IRX. Every delay is longer than a tick, so each
   stage does a whole tick at once: plain loops, which the compiler turns into NEON where it may reorder floats. */
#define HALF (TICK / 2)
#define LINE 65536                                      /* the delay line slides through it, then moves back to the start */
#define SPAN (0x15BA * 4 + 1)                           /* its length */
static float rv[LINE] __attribute__((aligned(16))); static int rp = 1, rvon;
static FAST void add(float *restrict a, const float *restrict b, int n) { for (int i = 0; i < n; i++) a[i] += b[i]; }
static FAST void wall(const float *restrict x, float *m, const float *restrict d)       /* a reflection, damped */
{
    float s = m[-1];
    for (int i = 0; i < HALF; i++) m[i] = s = (x[i] - d[i] * 0.5f) * 0.75f + s * 0.25f;
}
static FAST void comb(float *restrict y, const float *restrict a, const float *restrict b, const float *restrict c, const float *restrict d)
{
    for (int i = 0; i < HALF; i++) y[i] = 0.625f * a[i] + 0.59375f * b[i] - 0.5625f * c[i] - 0.53125f * d[i];
}
static FAST void pass(float *restrict y, float *restrict m, const float *restrict d, float k)
{
    for (int i = 0; i < HALF; i++) { float z = d[i], w = y[i] - k * z; m[i] = w; y[i] = w * k + z; }
}
static FAST void reverb(const float *restrict in, float *restrict out)
{
    static float ev[2][HALF + 3], od[2][HALF + 3], hy[2][HALF + 3]; float x[2][HALF], g = depth / 32768.0f, *b;
    if (rp + SPAN + HALF > LINE) { memmove(rv, rv + rp - 1, SPAN * sizeof *rv); rp = 1; }
    b = rv + rp; rp += HALF;
#define M(o) (b + (o) * 4)
    for (int c = 0; c < 2; c++) {                       /* half-band filter down to 24 kHz */
        float *e = ev[c] + 3, *o = od[c] + 3;
        for (int i = 0; i < 3; i++) e[i - 3] = e[HALF - 3 + i], o[i - 3] = o[HALF - 3 + i];
        for (int i = 0; i < HALF; i++) e[i] = in[i * 4 + c], o[i] = in[i * 4 + 2 + c];
        for (int i = 0; i < HALF; i++) x[c][i] = ((o[i] + o[i - 3]) - (o[i - 1] + o[i - 2]) * 9 - e[i - 1] * 16) / 32 + 1e-15f;   /* never denormal */
    }
    /* The order matters: some taps lie 4 samples before a place written in the same tick, and must see what was there. */
    for (int c = 0; c < 2; c++) for (int i = 0; i < 3; i++) hy[c][i] = hy[c][HALF + i];
    comb(hy[0] + 3, M(0x14C2), M(0x11BC), M(0x0BC4), M(0x0A00)); comb(hy[1] + 3, M(0x10BD), M(0x0DC1), M(0x07C1), M(0x06CD));
    wall(x[0], M(0x15BA), M(0x11C0)); wall(x[1], M(0x11BB), M(0x0DC3));
    wall(x[0], M(0x0DC0), M(0x05C1)); wall(x[1], M(0x09C1), M(0x09C2));
    pass(hy[0] + 3, M(0x05C0), M(0x05C0 - 0x1A5), 0.75f); pass(hy[1] + 3, M(0x041A), M(0x041A - 0x1A5), 0.75f);
    pass(hy[0] + 3, M(0x0274), M(0x0274 - 0x139), 0.71875f); pass(hy[1] + 3, M(0x013A), M(0x013A - 0x139), 0.71875f);
    for (int c = 0; c < 2; c++) {
        float *y = hy[c] + 3;
        for (int i = 0; i < HALF; i++) {                /* and up again */
            out[i * 4 + c] += y[i - 2] * g; out[i * 4 + 2 + c] += ((y[i - 2] + y[i - 1]) * 9 - y[i - 3] - y[i]) * (g / 16);
        }
    }
}

void syn_mix(float *lr, int n)
{
    static float dry[TICK * 2] __attribute__((aligned(16))), wet[TICK * 2] __attribute__((aligned(16))); static int have;
    while (n > 0) {
        if (!have) {
            syn_lock();
            effects(); sequences(); voices();
            memset(dry, 0, sizeof dry); memset(wet, 0, sizeof wet);
            for (int i = 0; i < NV; i++) if (vo[i].state) render(&vo[i], vo[i].wet && depth ? wet : dry);
            after();
            syn_unlock();
            if (depth) { rvon = 1; reverb(wet, dry); add(dry, wet, TICK * 2); }
            else if (rvon) { rvon = 0; memset(rv, 0, sizeof rv); }
            have = TICK;
        }
        int k = have < n ? have : n; add(lr, dry + (TICK - have) * 2, k * 2);
        lr += k * 2; n -= k; have -= k;
    }
}
