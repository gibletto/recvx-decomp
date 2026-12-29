/* Sdr* sound driver commands, forwarded to synth.c. */
#include "../../../ps2/veronica/prog/ps2_snddrv.h"
#include "../../../ps2/veronica/prog/ps2_sg_sd.h"
#include <SDL.h>
#include "snd.h"
#include "synth.h"

SND_STATUS get_iop_snddata; int iop_data_buff = 0x1000;
static unsigned char iop[1 << 20];                      /* what the game sends lands here first */
static SDL_mutex *mx;

void syn_lock(void) { SDL_LockMutex(mx); }
void syn_unlock(void) { SDL_UnlockMutex(mx); }
void synth_mix(float *lr, int n) { if (mx) syn_mix(lr, n); }

unsigned int CpSifDmaTransEEToIOP(unsigned src, unsigned dst, unsigned n, unsigned m, unsigned f) { if (dst < sizeof iop && n <= sizeof iop - dst) memcpy(iop + dst, (void *)src, n); return 1; }
int sceSifDmaStat(unsigned id) { return -1; }
void CpEEWait(int n) {}

/* The size arrives from the bank's own header; the checksum goes back and the game sends again if it differs. */
static int fit(int n) { int m = sizeof iop - iop_data_buff; return n < 0 ? 0 : n > m ? m : n; }
static short sum(int n) { short s = 0; for (int i = 0; i < n; i++) s += (signed char)iop[iop_data_buff + i]; return s; }
static int se_bank(int port) { return port ? port + 3 : 0; }
int SdrHDDataSet(int port, int size) { size = fit(size); syn_head(port, iop + iop_data_buff, size); get_iop_snddata.midi_sum[port & 3] = sum(size); return 0; }
int SdrHDDataSet2(int port, int size) { size = fit(size); syn_head(se_bank(port), iop + iop_data_buff, size); if ((unsigned)port < 5) get_iop_snddata.se_sum[port] = sum(size); return 0; }
int SdrBDDataTrans(int bank, int adrs, int size, int flag)
{
    int from = iop_data_buff + (flag ? 204800 : 0), room = sizeof iop - from;
    syn_body(bank, adrs, iop + from, size < room ? size : room); return 0;
}
int SdrBDDataSet(int port) { syn_ready(port); return 0; }
int SdrBDDataSet2(int port) { syn_ready(se_bank(port)); return 0; }
int SdrSQDataSet(int port, int size) { syn_seqs(port, iop + iop_data_buff, fit(size)); return 0; }

int SdrSeReq(int req, char vol, char pan, short pitch) { syn_se(req >> 16 & 127, req >> 8 & 127, req & 127, vol < 0 ? 127 : vol, pan < 0 ? 64 : pan, pitch < 0 ? 0x2000 : pitch); return 0; }
int SdrSeChg(int req, char vol, char pan, short pitch) { syn_se_set(req >> 16 & 127, req >> 8 & 127, req & 127, vol, pan, pitch); return 0; }
int SdrSeCancel(int req) { syn_se_stop(req >> 16 & 127, req & 127); return 0; }
int SdrSeAllStop() { syn_se_stop_all(); return 0; }
int SdrBgmReq(unsigned char port, unsigned char bank, unsigned char vol, unsigned char block) { syn_play(port, bank, vol, block); return 0; }
int SdrBgmStop(unsigned char port) { syn_stop(port); return 0; }
int SdrBgmChg(int port, char vol, char pan, short pitch) { syn_set(port, vol & 127, pan & 127, (pitch & 0x3FFF) - 0x2000); return 0; }
int SdrMasterVol(unsigned short v) { syn_volume(v); return 0; }
int SdrSetOutputMode(int mode) { syn_mono(!mode); return 0; }
/* Both halves of the chip always get the same settings: "hall", with a depth for each room. */
int SdrSetRev(unsigned core, unsigned mode, short depth, unsigned char delay, unsigned char fb) { syn_reverb(mode ? depth : 0); return 0; }

int SdrInit() { if (!mx) mx = SDL_CreateMutex(); return 0; }
int SdrSetIopData() { return 0; }
int SdrSendReq(int mode) { return 0; }
int SdrGetStateSend(int c, int d) { return 0; }
int get_iopsnd_info() { for (int i = 0; i < 6; i++) get_iop_snddata.se_info[i] = syn_se_on[i]; get_iop_snddata.midi_info = syn_bgm_on; return 0; }
