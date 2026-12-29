/* 60 fps interpolation (30 Hz tick rate). Draws an extra frame halfway between the previous and current tick by blending
   the camera, joint matrices and effect positions, then restores them. Camera cuts and teleports are not blended.
   HUD and text are redrawn from the previous tick. */
#include "../../../ps2/veronica/prog/ps2_dummy.h"
#include "../../../ps2/veronica/prog/main.h"
#include "../../../ps2/veronica/prog/camera.h"
#include "rd.h"
#include "prim.h"
#include "mid.h"
#include "../sys/host.h"

enum { MODELS = 768, JOINTS = 16384 };
typedef float MTX[16];
struct ent { BH_PWORK *ep; O_WORK *ow; int n, at; };
static struct ent was[MODELS], now[MODELS]; static int nwas, nnow;      /* models of the last tick's frame, of this one's */
static MTX *old, *real; static int joints;                              /* their matrices then; the true ones while blended */
static uint8_t blended[MODELS];
static CAM_WORK cam_was, cam_real; static int cam_mixed;
static struct { unsigned flg; unsigned short id, type; float p[3], s[3]; int a[3]; } ef[512];
static int have, inside; static unsigned done_at;
int cvx_mid_mute;                                                       /* sounds asked for by the frame between are the tick's own */

static float mid(float a, float b) { return (a + b) * 0.5f; }
static int turn(int a, int b) { return b - (short)(b - a) / 2; }        /* angles: 65536 a turn */
static float far2(const float *a, const float *b) { float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2]; return x * x + y * y + z * z; }

/* half way between two matrices of a turn, a move and a size: the average, each axis back to its length */
static void half(float *d, const float *a, const float *b)
{
    for (int r = 0; r < 3; r++) {
        const float *p = a + r * 4, *q = b + r * 4; float x = mid(p[0], q[0]), y = mid(p[1], q[1]), z = mid(p[2], q[2]);
        float l = x * x + y * y + z * z, want = mid(p[0] * p[0] + p[1] * p[1] + p[2] * p[2], q[0] * q[0] + q[1] * q[1] + q[2] * q[2]), k;
        if (l < want * 0.1f) { memcpy(d, b, 64); return; }              /* more than two thirds of a half turn: no telling which way */
        k = sqrtf(want / l); if (!(l > 0)) k = 1;
        d[r * 4] = x * k; d[r * 4 + 1] = y * k; d[r * 4 + 2] = z * k;
    }
    for (int i = 12; i < 15; i++) d[i] = mid(a[i], b[i]);
}

static int same(const struct ent *e) { return (e->ep->flg & 1) && e->ep->mlwP && e->ep->mlwP->owP == e->ow && (int)e->ep->mlwP->obj_num == e->n; }
static void blend(const struct ent *e)
{
    MTX *a = old + e->at;
    if (far2(&a[0][12], &e->ow[0].mtx[12]) > 100.0f) return;            /* 10 units, half a person, in a thirtieth of a second */
    for (int i = 0; i < e->n; i++) { MTX m; memcpy(m, e->ow[i].mtx, 64); half(m, a[i], e->ow[i].mtx); memcpy(e->ow[i].mtx, m, 64); }
}

/* a model is drawn */
void cvx_mid_seen(void *p)
{
    BH_PWORK *ep = p; int n = ep->mlwP->obj_num;
    if (!old || inside || nnow == MODELS || n <= 0 || joints + n > JOINTS || !ep->mlwP->owP) return;
    for (int i = nnow - 1; i >= 0; i--) if (now[i].ep == ep || now[i].ow == ep->mlwP->owP) return;    /* a mirror's, or joints two share */
    now[nnow++] = (struct ent){ ep, ep->mlwP->owP, n, joints }; joints += n;
}
/* a model's matrices were made anew in the drawing block, from its place */
void cvx_mid_calc(void *p)
{
    if (inside) for (int i = 0; i < nwas; i++) if (was[i].ep == p) { if (blended[i]) blend(&was[i]); return; }
}

int cvx_mid_ready(unsigned swaps) { return have && done_at + 1 == swaps; }

/* everything half way */
void cvx_mid_begin(void)
{
    static int no = -1; if (no < 0) no = getenv("CVX_NO") ? atoi(getenv("CVX_NO")) : 0;
    inside = cvx_mid_mute = 1;
    /* a cut: people are often set down a little differently for the new shot, so nothing is blended and the new shot is there at once */
    const CAM_WORK *a = &cam_was; cam_mixed = 0;
#define NEAR(f) (abs((short)(cam.f - a->f)) < 0x1000)
    int goes_on = !(no & 4) && cam.ncut == a->ncut && far2(&a->px, &cam.px) < 225.0f && NEAR(ax) && NEAR(ay) && NEAR(az) && NEAR(pers) && fabsf(cam.ln - a->ln) < 15.0f;
#undef NEAR
    if (!goes_on && !(no & 4)) { memset(blended, 0, sizeof blended); return; }
    for (int i = 0; i < nwas; i++) {
        const struct ent *e = &was[i];
        if (!(blended[i] = !(no & 1) && same(e))) continue;
        for (int j = 0; j < e->n; j++) memcpy(real[e->at + j], e->ow[j].mtx, 64);
        blend(e);
    }
    for (int i = 0; i < 512 && !(no & 2); i++) {
        O_WRK *o = &eff[i];
        if (!(o->flg & 3) || !(ef[i].flg & 3) || o->id != ef[i].id || o->type != ef[i].type || far2(ef[i].p, &o->px) > 100.0f) continue;
        o->px = mid(ef[i].p[0], o->px); o->py = mid(ef[i].p[1], o->py); o->pz = mid(ef[i].p[2], o->pz);
        o->ax = turn(ef[i].a[0], o->ax); o->ay = turn(ef[i].a[1], o->ay); o->az = turn(ef[i].a[2], o->az);
        o->sx = mid(ef[i].s[0], o->sx); o->sy = mid(ef[i].s[1], o->sy); o->sz = mid(ef[i].s[2], o->sz);
    }
    if (goes_on) {
        cam_real = cam; cam_mixed = 1;
        cam.px = mid(a->px, cam.px); cam.py = mid(a->py, cam.py); cam.pz = mid(a->pz, cam.pz); cam.ln = mid(a->ln, cam.ln);
        cam.ofx = mid(a->ofx, cam.ofx); cam.ofy = mid(a->ofy, cam.ofy); cam.ofz = mid(a->ofz, cam.ofz);
        cam.ax = turn(a->ax, cam.ax); cam.ay = turn(a->ay, cam.ay); cam.az = turn(a->az, cam.az); cam.pers = turn(a->pers, cam.pers);
        bhControlCamera();
    }
}
/* everything back (the effects' slots: cvx_between) */
void cvx_mid_end(void)
{
    for (int i = nwas - 1; i >= 0; i--) if (blended[i]) for (int j = 0; j < was[i].n; j++) memcpy(was[i].ow[j].mtx, real[was[i].at + j], 64);
    if (cam_mixed) { cam = cam_real; bhControlCamera(); }
    inside = cvx_mid_mute = 0;
}
/* the tick's own frame is drawn: what the next one starts from */
void cvx_mid_keep(unsigned swaps)
{
    if (!old) { old = malloc(JOINTS * sizeof *old); real = malloc(JOINTS * sizeof *real); if (!old || !real) { fprintf(stderr, "no memory for interpolation\n"); exit(1); } joints = nnow = 0; return; }
    for (int i = 0; i < nnow; i++) for (int j = 0; j < now[i].n; j++) memcpy(old[now[i].at + j], now[i].ow[j].mtx, 64);
    memcpy(was, now, nnow * sizeof *now); nwas = nnow; nnow = joints = 0;
    for (int i = 0; i < 512; i++) {
        const O_WRK *o = &eff[i]; ef[i].flg = o->flg;
        if (!(o->flg & 3)) continue;
        ef[i].id = o->id; ef[i].type = o->type; memcpy(ef[i].p, &o->px, 12); memcpy(ef[i].a, &o->ax, 12); memcpy(ef[i].s, &o->sx, 12);
    }
    cam_was = cam; have = 1; done_at = swaps;
}
