/* Plays the game for the vis.bin recorder (PC builds with -DCVX_RECORD=ON): a bot, and a tour of every camera of a room. */
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include "../../../ps2/veronica/prog/types.h"
#include "../../../ps2/veronica/prog/main.h"
/* CVX_BOT=seed: plays by itself, the same way for the same seed: walks and runs until something is in the way, turns, looks around, aims
   and fires. Returns the buttons for this tick. */
unsigned record_bot(void)
{
    enum { UP = 0x1000, RIGHT = 0x2000, DOWN = 0x4000, LEFT = 0x8000, R1 = 8, CROSS = 0x40, RUN = 0x80 };
    static unsigned rnd, now; static int on = -1, left, stuck, still; static float ox, oz;
    if (on < 0) { const char *e = getenv("CVX_BOT"); on = e != NULL; rnd = e ? atoi(e) * 7919 + 1 : 0; }
    if (!on) return 0;
#define R(n) ((int)((rnd = rnd * 1103515245 + 12345) >> 16 & 0x7FFF) % (n))
    float dx = plp->px - ox, dz = plp->pz - oz; int moved = dx * dx + dz * dz > 0.01f; ox = plp->px; oz = plp->pz;
    still = moved ? 0 : still + 1;
    stuck = (now & UP) && !moved ? stuck + 1 : 0;
    if (still > 150) { if (still % 40 < 3) return CROSS; if (still > 400) still = 0; }      /* a text or a scene */
    if (stuck > 6) { stuck = 0; now = R(2) ? LEFT : RIGHT; left = 8 + R(24); if (!R(3)) now |= DOWN; }
    else if (--left <= 0) {
        if (now & R1 && !(now & CROSS)) { now |= CROSS; left = 20 + R(50); }
        else switch (R(8)) {
            case 0: case 1: now = R1; left = 14; if (!R(2)) now |= R(2) ? LEFT : RIGHT; break;
            case 2: now = R(2) ? LEFT : RIGHT; left = 6 + R(30); break;
            case 3: now = UP; left = 40 + R(60); break;
            case 4: now = UP | RUN | (R(2) ? LEFT : RIGHT); left = 20 + R(40); break;
            default: now = UP | RUN; left = 50 + R(90);
        }
    }
    return now & CROSS && now & R1 ? (left & 7 ? now : now & ~CROSS) : now;
#undef R
}
/* CVX_TOUR=seed: every camera of the room, one after another, 16 ticks each time. The player is put into one of the cut's areas; then the
   place the camera follows (what it works its own out from) goes along the edges and across the box around all of the cut's areas and
   10 more on each side, later from anywhere to anywhere in it; every third time around all areas of the room. The enemies go far away. */
int tour_wide;                                          /* the camera goes further than the cut's areas would take it */
int tour_wait;                                          /* the camera has not come to rest */
static struct { int on, n, cut, area, pass, set; unsigned rnd; float x, z, a0, b0, a1, b1; CUT_WRK *c; uint8_t been[256]; } tr = { -1 };
static float tr_f(void) { return ((tr.rnd = tr.rnd * 1103515245 + 12345) >> 16 & 0x7FFF) / 32768.0f; }
static int touring(void) { return tr.on > 0 && !(sys->st_flg & 1) && rom->cut_n && plp->hp >= 0; }
void tour_camera(void)                                  /* from bhControlActiveCamera */
{
    if (!touring() || !tr.c) return;
    int k = (tr.n - 1) % 16; float f = k < 6 ? 0 : (k - 6) / 9.0f;
    cam.plx = tr.a0 + (tr.a1 - tr.a0) * f; cam.plz = tr.b0 + (tr.b1 - tr.b0) * f;
}
static void tour(void)
{
    if (tr.on < 0) { const char *e = getenv("CVX_TOUR"); tr.on = e != NULL; tr.rnd = e ? atoi(e) * 7919 + 1 : 0; }
    if (!touring()) return;
    for (int i = 0; i < rom->ene_n; i++) ene[i].px = 9000 + i * 50;
    tour_wait = tr.n % 16 < 6;
    if (!tour_wait) tr.been[cam.ncut & 255] = 1;
    if (tr.n % 400 == 399) { FILE *f = fopen("cuts.txt", "w"); int a = 0, b = 0; for (int i = 0; i < rom->cut_n; i++) if (rom->cutp[i].cuttp && rom->cutp[i].ctab_n) { a++; b += tr.been[i]; } if (f) { fprintf(f, "%d of %d, pass %d\n", b, a, tr.pass); fclose(f); } }
    if (tr.n++ % 16 == 0) for (int k = 0; k < 1200; k++) {
        if (tr.cut >= rom->cut_n) { tr.cut = tr.area = 0; tr.pass++; }
        CUT_WORK *w = &rom->cutp[tr.cut]; if (!w->cuttp || tr.area >= w->ctab_n) { tr.cut++; tr.area = 0; continue; }
        CUT_WRK *c = tr.c = &w->cuttp[tr.area++]; tr.x = c->minx + (c->maxx - c->minx) * tr_f(); tr.z = c->minz + (c->maxz - c->minz) * tr_f();
        for (int i = 0; i < rom->cut_n; i++) rom->cutp[i].flg = i == tr.cut ? rom->cutp[i].flg | 1 : rom->cutp[i].flg & ~1;    /* events switch areas on and off: here ours is the only one */
        tr.set = 1;
        float x0 = 1e9f, x1 = -1e9f, z0 = 1e9f, z1 = -1e9f;
        for (int i = 0; i < w->ctab_n; i++) { c = &w->cuttp[i]; if (c->minx < x0) x0 = c->minx; if (c->maxx > x1) x1 = c->maxx; if (c->minz < z0) z0 = c->minz; if (c->maxz > z1) z1 = c->maxz; }
        tour_wide = tr.pass % 3 == 2;
        if (tour_wide) for (int i = 0; i < rom->cut_n; i++) for (int j = 0; j < rom->cutp[i].ctab_n && rom->cutp[i].cuttp; j++) { c = &rom->cutp[i].cuttp[j]; if (c->minx < x0) x0 = c->minx; if (c->maxx > x1) x1 = c->maxx; if (c->minz < z0) z0 = c->minz; if (c->maxz > z1) z1 = c->maxz; }
        x0 -= 10; z0 -= 10; x1 += 10; z1 += 10;
        static const uint8_t way[6][2] = { { 0, 3 }, { 1, 2 }, { 0, 1 }, { 1, 3 }, { 3, 2 }, { 2, 0 } }; int p = tr.pass + tr.area;
        if (tr.pass < 18) { int a = way[p % 6][0], b = way[p % 6][1]; tr.a0 = a & 1 ? x1 : x0; tr.b0 = a & 2 ? z1 : z0; tr.a1 = b & 1 ? x1 : x0; tr.b1 = b & 2 ? z1 : z0; }
        else { tr.a0 = x0 + (x1 - x0) * tr_f(); tr.a1 = x0 + (x1 - x0) * tr_f(); tr.b0 = z0 + (z1 - z0) * tr_f(); tr.b1 = z0 + (z1 - z0) * tr_f(); }
        break;
    }
    if (tr.c) {
        if (plp->mode2) plp->mode2 = plp->mode3 = 0;    /* a stair would hold on to the player */
        if (tr.set) { tr.set = 0; plp->flr_no = tr.c->flr_no; plp->gpx = tr.x; plp->gpz = tr.z; if (cam.ncut != tr.cut) { cam.ocut = cam.ncut; cam.ncut = tr.cut; bhSetCut(tr.cut, 1); } }
        plp->px = plp->gpx = tr.x; plp->pz = plp->gpz = tr.z; plp->flr_no = tr.c->flr_no; plp->py = plp->gpy = rom->grand[tr.c->flr_no + 2];
    }
}
/* once a tick, before the game's own */
void record_tick(void)
{
    tour();
    if ((getenv("CVX_BOT") || getenv("CVX_TOUR")) && plp->hp < 100) plp->hp = 100;
}
