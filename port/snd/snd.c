#include <SDL.h>
#include "snd.h"
#include "../sys/host.h"

int snd_mono;
static SDL_AudioDeviceID dev; static FILE *wav; static unsigned wrote;

void snd_mix(float *lr, int n)
{
    memset(lr, 0, n * 8);
    adx_mix(lr, n); synth_mix(lr, n); movie_mix(lr, n);
    if (snd_mono) for (int i = 0; i < n; i++) lr[i * 2] = lr[i * 2 + 1] = (lr[i * 2] + lr[i * 2 + 1]) * 0.5f;
}
static void to16(int16_t *o, const float *f, int n) { for (int i = 0; i < n; i++) o[i] = f[i] > 32767 ? 32767 : f[i] < -32768 ? -32768 : (int)f[i]; }
static void SDLCALL cb(void *u, Uint8 *out, int len)
{
    static float b[4096 * 2]; int n = len / 4; int16_t *o = (int16_t *)out;
    while (n > 0) { int k = n > 4096 ? 4096 : n; snd_mix(b, k); to16(o, b, k * 2); o += k * 2; n -= k; }
}
void snd_open(void)
{
    SDL_AudioSpec want = { 0 }, got;
    if (host_fast) { const char *w = getenv("CVX_WAV"); if (w && (wav = fopen(w, "wb"))) fseek(wav, 44, SEEK_SET); return; }
    if (SDL_InitSubSystem(SDL_INIT_AUDIO)) { fprintf(stderr, "sound: %s\n", SDL_GetError()); return; }
    want.freq = SND_HZ; want.format = AUDIO_S16SYS; want.channels = 2; want.samples = 1024; want.callback = cb;
    dev = SDL_OpenAudioDevice(NULL, 0, &want, &got, 0);
    if (!dev) { fprintf(stderr, "sound: %s\n", SDL_GetError()); return; }
    SDL_PauseAudioDevice(dev, 0);
}
void snd_step(int us)
{
    static int rest; static float b[4800 * 2]; static int16_t s[4800 * 2]; int n;
    rest += us * 48; n = rest / 1000; rest -= n * 1000; if (n > 4800) n = 4800;
    snd_mix(b, n);
    if (wav) {
        to16(s, b, n * 2); fwrite(s, 4, n, wav); wrote += n * 4;
        uint32_t h[11] = { 0x46464952, wrote + 36, 0x45564157, 0x20746D66, 16, 0x00020001, SND_HZ, SND_HZ * 4, 0x00100004, 0x61746164, wrote };
        long at = ftell(wav); fseek(wav, 0, SEEK_SET); fwrite(h, 4, 11, wav); fseek(wav, at, SEEK_SET); fflush(wav);
    }
}
