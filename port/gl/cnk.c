/* Chunk model renderer. Transforms and lights each vertex once and writes strips to the frame's vertex stream.
   Replaces the VU1 programs, ps2_Vu1Strip.c, ps2_Vu1Scissor2.c and the vertex and strip handlers in ps2_NinjaCnk.c. */
#include "../../../ps2/veronica/prog/ps2_Vu1Strip.h"
#include "../../../ps2/veronica/prog/ps2_NinjaCnk.h"
#include "../../../ps2/veronica/prog/ps2_NaFog.h"
#include "../../../ps2/veronica/prog/ps2_NaView.h"
#include "../../../ps2/veronica/prog/ps2_NaMath.h"
#include "../../../ps2/veronica/prog/ps2_NaMatrix.h"
#include "../../../ps2/veronica/prog/ps2_dummy.h"
#include "../../../ps2/veronica/prog/main.h"
#include "prim.h"

/* ---- variables of the replaced files */
float fVu1Projection, fVu1NearClip, fVu1InvNearClip, fVu1FarClip, fVu1OffsetX, fVu1OffsetY, fVu1AspectW = 1, fVu1AspectH = 1;
VU1_COLOR vu1Diffuse = { 128, 128, 128, 128 }, vu1Specula = { 31, 31, 31, 31 }, vu1Ambient = { 1, 1, 1, 1 };
float fVu1AlphaRatio = 128.0f;
extern unsigned int ulNaFogState;
extern float Ps2_zbuff_a, Ps2_zbuff_b;
extern unsigned int ulNaCnkFlagConstAttr, ulNaCnkFlagConstMaterial, ulCnkCurrentDrawMode, ulDrawGeneralPurposeWater;
extern unsigned char ucNaCnkAttr;
extern unsigned short usCnkCsPolColorCalcFunc[8], *uspCnkCrntTexColCalcTbl;
extern VU1_STRIP_BUF *pNaCnkVerBufTop;
extern CNK_LIGHTING *pNaCnkCrntLighting;
extern VU1_COLOR NaCnkConstantMaterial, NaCnkDiffuseMaterial;
extern float fNaCnkAlphaMaterial;
extern int Vu0ClipFlag;
extern float fNaFogNear, fNaFogFar;
#if defined(__ARM_NEON) && !defined(CVX_SCALAR)
#define NEON 1
#endif

void vu1SetScreenProjection(float d) { fVu1Projection = d; _Make_ClipMatrix(ClipMatrix2, d, _fNaViwClipNear, _fNaViwClipFar); }
void vu1SetNearFarClip(float n, float f) { fVu1NearClip = n; fVu1FarClip = f; fVu1InvNearClip = 1.0f / n; _Make_ClipMatrix(ClipMatrix2, fVu1Projection, n, f); }
void vu1SetScreenOffset(float x, float y) { fVu1OffsetX = x; fVu1OffsetY = y; }
void vu1SetScreenAspect(float w, float h) { fVu1AspectW = w; fVu1AspectH = h; }
static void scale(VU1_COLOR *d, const VU1_COLOR *s, float k) { d->fR = s->fR * k; d->fG = s->fG * k; d->fB = s->fB * k; d->fA = s->fA * k; }
void vu1SetDiffuseMaterial(VU1_COLOR *c) { scale(&vu1Diffuse, c, 128.0f); }
void vu1SetSpeculaMaterial(VU1_COLOR *c) { scale(&vu1Specula, c, 31.0f); }
void vu1SetAmbient(VU1_COLOR *c) { vu1Ambient = *c; }
void vu1SetAlphaRatio(float a) { fVu1AlphaRatio = 128.0f * a; }
int _Clip_Screen(float *c)                              /* outside the screen's middle: the console's test, unit 2048,2048 240 by 320 */
{
    float x = c[0] - 2048.0f, y = (c[1] - 2048.0f) * 0.75f; int r = 0;
    if (x > 240) r |= 1; if (x < -240) r |= 2; if (y > 240) r |= 4; if (y < -240) r |= 8;
    return r;
}

/* ---------------------------------------------------------------- vertices */

/* fPad1 of a cached vertex holds the sides of the view it lies outside of, and whether its normal points away */
#define OUT(v) (*(unsigned *)&(v)->fPad1)
enum { ONEAR = 1, OFAR = 2, OL = 4, OR = 8, OT = 16, OB = 32, AWAY = 64 };

static struct { float ax, ay, x0, x1, y0, y1, nz, fz; float fs, fe; } vw;

static void view_now(void)
{
    vw.ax = fNaViwAspectW * _nj_screen_.dist; vw.ay = fNaViwAspectH * _nj_screen_.dist;
    vw.x0 = 1728.0f - fNaViwOffsetX; vw.x1 = vw.x0 + 640; vw.y0 = 1808.0f - fNaViwOffsetY; vw.y1 = vw.y0 + 480;
    vw.nz = _fNaViwClipNear; vw.fz = _fNaViwClipFar;
}

static inline unsigned place(VU1_STRIP_BUF *b)
{
    float z = b->fVz, X = b->fVx * vw.ax, Y = b->fVy * vw.ay, q = z != 0 ? 1.0f / z : 3e38f; unsigned o;
    b->fSx = X * q; b->fSy = Y * q; b->fIz = q;
    o = (z < vw.nz) | (z > vw.fz) << 1 | (X < vw.x0 * z) << 2 | (X > vw.x1 * z) << 3 | (Y < vw.y0 * z) << 4 | (Y > vw.y1 * z) << 5;
    return OUT(b) = o;
}

/* the lights of the vertices being transformed, those that reach them, and the matrix */
static struct { CNK_LIGHT on[8]; int n, rigid; } lit;
static const float *xM;
/* the model's vertices, waiting: see vertices() */
static struct { float M[16]; VU1_STRIP_BUF *b; const float *p; int first, n, stride, nofs, wait, near, level; unsigned out, sum[4]; } vp;

static __attribute__((unused)) unsigned transform_c(VU1_STRIP_BUF *b, const float *p, int n, int stride, int nofs)
{
    const float *M = xM;
    const float m0 = M[0], m1 = M[1], m2 = M[2], m4 = M[4], m5 = M[5], m6 = M[6], m8 = M[8], m9 = M[9], m10 = M[10], tx = M[12], ty = M[13], tz = M[14];
    int i; unsigned all = 63; int fog = ulNaFogState;
    for (; n > 0; n--, p += stride, b++) {
        float x = p[0], y = p[1], z = p[2], vx, vy, vz, nx, ny, nz, r = 0, g = 0, bl = 0;
        vx = b->fVx = m0 * x + m4 * y + m8 * z + tx; vy = b->fVy = m1 * x + m5 * y + m9 * z + ty; vz = b->fVz = m2 * x + m6 * y + m10 * z + tz;
        all &= place(b);
        b->fFog = fog ? njCalcFogPowerEx(b->fIz) : 255.0f;
        if (!nofs) continue;
        x = p[nofs]; y = p[nofs + 1]; z = p[nofs + 2];
        nx = m0 * x + m4 * y + m8 * z; ny = m1 * x + m5 * y + m9 * z; b->fNz = nz = m2 * x + m6 * y + m10 * z;
        if (nz > 0) OUT(b) |= AWAY;
        for (i = 0; i < lit.n; i++) {
            const CNK_LIGHT *l = &lit.on[i]; float d;
            if (!l->ulMode) { d = nx * l->fCx + ny * l->fCy + nz * l->fCz; if (d <= 0) continue; d *= l->fI; }
            else {
                float lx = l->fCx - vx, ly = l->fCy - vy, lz = l->fCz - vz, rr = lx * lx + ly * ly + lz * lz;
                if (l->fFarRR <= rr) continue;
                d = nx * lx + ny * ly + nz * lz; if (d <= 0) continue;
                d /= sqrtf(rr); if (l->fNearRR < rr) d *= l->fNearRR / rr;
            }
            r += d * l->fR; g += d * l->fG; bl += d * l->fB;
        }
        b->fIr = r; b->fIg = g; b->fIb = bl;
    }
    return all;
}

/* ---------------------------------------------------------------- strips */

/* a vertex on its way to the stream, kept for cutting at the near plane */
typedef struct { const VU1_STRIP_BUF *b; float u, v; } SV;

static struct { int fn, fogmul, tex; float D[3], S[3], A[3], one; unsigned a; const RDTex *t; } col;

static inline float c01(float f) { return f < 0 ? 0 : f > 1 ? 1 : f; }
static inline float p17(float f) { float a = f * f; a *= a; a *= a; a *= a; return a * f; }

static void colour_mode(int fn, int tex, int fog)
{
    col.fn = fn; col.tex = tex; col.fogmul = fog && rd_fog_black && ulNaFogState; col.t = &rd_tex[cvx_tex];
    memcpy(col.A, &vu1Ambient, 12); col.one = 0;
    col.a = rd_b(fVu1AlphaRatio * 2) << 24;
}
/* what one is for the colours to come: RD_ONE, or 1 for the console's own numbers */
static void colour_one(float one)
{
    const float *d = &vu1Diffuse.fR, *s = &vu1Specula.fR;
    if (col.one == one) return;
    col.one = one; for (int i = 0; i < 3; i++) { col.D[i] = d[i] * one; col.S[i] = s[i] * one; }
}

static float brightest;                                 /* of the colours made, before they are cut to 255 */
static inline uint32_t colour(const VU1_STRIP_BUF *b)
{
    float o[3], I[3] = { b->fIr, b->fIg, b->fIb }, m = col.fogmul ? b->fFog * (1.0f / 255) : 1.0f; uint32_t a = col.a; int i;
    switch (col.fn) {
    case 0: for (i = 0; i < 3; i++) o[i] = I[i] * 128.0f * col.one; a = rd_b(b->fA * 512.0f) << 24; break;
    case 1: for (i = 0; i < 3; i++) o[i] = col.D[i]; break;
    case 2: for (i = 0; i < 3; i++) o[i] = 128.0f * col.one; break;
    case 3: for (i = 0; i < 3; i++) o[i] = c01(I[i]) * col.D[i]; break;
    case 4: for (i = 0; i < 3; i++) o[i] = c01(I[i] + col.A[i]) * col.D[i]; break;
    case 5: for (i = 0; i < 3; i++) o[i] = c01(I[i]) * col.D[i] + c01(I[i] - 1) * col.S[i]; break;
    case 6: for (i = 0; i < 3; i++) o[i] = c01(I[i]) * col.D[i] + c01(I[i] + col.A[i] - 1) * col.S[i]; break;
    case 7: for (i = 0; i < 3; i++) o[i] = c01(I[i]) * col.D[i] + c01(p17(I[i])) * col.S[i]; break;
    case 8: for (i = 0; i < 3; i++) o[i] = c01(I[i] + col.A[i]) * col.D[i] + c01(I[i] - 1) * col.S[i]; break;
    case 9: for (i = 0; i < 3; i++) { float j = I[i] + col.A[i]; o[i] = c01(j) * col.D[i] + c01(j - 1) * col.S[i]; } break;
    default: for (i = 0; i < 3; i++) { float j = I[i] + col.A[i]; o[i] = c01(j) * col.D[i] + c01(p17(j)) * col.S[i]; } break;
    }
    for (i = 0; i < 3; i++) if (o[i] * m > brightest) brightest = o[i] * m;
    return rd_b(o[0] * m) | rd_b(o[1] * m) << 8 | rd_b(o[2] * m) << 16 | a;
}

static inline void put(RV *o, const SV *s, float ox, float oy)
{
    const VU1_STRIP_BUF *b = s->b; float w = b->fVz;
    o->x = (ox + b->fSx) * w; o->y = (oy + b->fSy) * w; o->z = rd_depth(b->fIz) * w; o->w = w;
    o->c = colour(b); o->f = b->fFog;
    if (col.tex) { o->u = s->u * col.t->us + col.t->uo; o->v = s->v * col.t->vs + col.t->vo; } else o->u = o->v = 0;
}

#ifdef NEON
#include "cnk_neon.h"
#define transform transform4
#else
#define transform transform_c
static void put_all(RV *o, const SV *s, int n, float ox, float oy) { for (int i = 0; i < n; i++) put(o + i, s + i, ox, oy); }
#endif

/* the box, and a sum of places and normals that tells when the game has changed them */
static void bounds(const float *p, int n, int stride, int nofs, float *lo, float *hi, unsigned *sum)
{
#ifdef NEON
    F4 a = vld1q_f32(p), b = a; float t[4]; uint32x4_t s = veorq_u32(vreinterpretq_u32_f32(a), vreinterpretq_u32_f32(vld1q_f32(p + nofs)));
    for (p += stride; --n > 0; p += stride) {
        F4 v = vld1q_f32(p); __builtin_prefetch(p + stride * 28); a = vminq_f32(a, v); b = vmaxq_f32(b, v);
        s = vaddq_u32(vextq_u32(s, s, 1), veorq_u32(vreinterpretq_u32_f32(v), vreinterpretq_u32_f32(vld1q_f32(p + nofs))));
    }
    vst1q_u32(sum, s);
    vst1q_f32(t, a); memcpy(lo, t, 12); vst1q_f32(t, b); memcpy(hi, t, 12);
#else
    unsigned s = 0; const unsigned *q = (const unsigned *)p;
    for (int i = 0; i < n; i++, q += stride) for (int j = 0; j < 3; j++) s = (s ^ q[j] ^ q[nofs + j] * 31) * 0x01000193u;
    sum[0] = s; sum[1] = sum[2] = sum[3] = 0;
    memcpy(lo, p, 12); memcpy(hi, p, 12);
    for (p += stride; --n > 0; p += stride) for (int j = 0; j < 3; j++) { if (p[j] < lo[j]) lo[j] = p[j]; if (p[j] > hi[j]) hi[j] = p[j]; }
#endif
}

extern int cvx_mid_mute, host_frame;
static int cvx_twice(void) { static int on = -1; if (on < 0) on = getenv("CVX_TWICE") != NULL; return on; }
extern int cvx_room_now;
/* bounds(), and the room's of a tick's first frame (gl/mid.c) once more for its second: nothing of a room model bends */
static void bounds_kept(const float *p, int n, int stride, int nofs, float *lo, float *hi, unsigned *sum)
{
    static struct { const float *p; int n, step; float lo[3], hi[3]; unsigned sum[4]; } kept[1024]; __typeof__(kept[0]) *k = &kept[((uintptr_t)p >> 4) * 2654435761u >> 22];
    if (!cvx_room_now) { bounds(p, n, stride, nofs, lo, hi, sum); return; }
    if (!cvx_mid_mute && k->p == p && k->n == n && k->step == host_frame + 1) {
        memcpy(lo, k->lo, 12); memcpy(hi, k->hi, 12); memcpy(sum, k->sum, 16);
        if (cvx_twice()) { unsigned s[4]; bounds(p, n, stride, nofs, lo, hi, s); if (memcmp(s, sum, 16)) fprintf(stderr, "TWICE: the room's vertices changed between a tick's frames, tick %d\n", host_frame); }
        return;
    }
    bounds(p, n, stride, nofs, lo, hi, sum);
    if (cvx_mid_mute) { k->p = p; k->n = n; k->step = host_frame + 1; memcpy(k->lo, lo, 12); memcpy(k->hi, hi, 12); memcpy(k->sum, sum, 16); }
}

/* A chunk's vertices. A quarter of all lie in chunks wholly to one side of the view: their box tells, and then they only get the
   mark, nothing else of them is ever read. The box also tells which lights are too far away. Returns the sides all are outside of.
   The rest waits: most strips go from here straight to the stream (fused), only the others need the vertices worked out by themselves. */
static void worked_out(void) { if (vp.wait) { vp.wait = 0; xM = vp.M; transform(vp.b, vp.p, vp.n, vp.stride, vp.nofs); } }
static unsigned vertices(VU1_STRIP_BUF *b, const float *p, int n, int stride, int nofs)
{
    memcpy(vp.M, *pNaMatMatrixStuckPtr, sizeof vp.M); vp.b = b; vp.first = b - pNaCnkVerBufTop; vp.p = p; vp.n = n; vp.stride = stride; vp.nofs = nofs; vp.wait = vp.near = vp.level = 0; vp.out = 63;
    const float *M = vp.M; const CNK_LIGHTING *ls = pNaCnkCrntLighting; float lo[3], hi[3], v[3], e[3][3], len = 0, r; unsigned o = 0; int i, j;
    view_now(); lit.n = lit.rigid = 0;
    if (n <= 0) return 63;
    if (n >= 8) {
        bounds_kept(p, n, stride, nofs, lo, hi, vp.sum);
        vp.level = lo[1] == hi[1];                      /* (water without a wave) */
        for (j = 0; j < 3; j++) v[j] = M[12 + j];
        for (i = 0; i < 3; i++) for (j = 0; j < 3; j++) { v[j] += M[i * 4 + j] * (lo[i] + hi[i]) * 0.5f; e[i][j] = M[i * 4 + j] * (hi[i] - lo[i]) * 0.5f; }
        /* the most a x + b y + c z gets in the box, with room for rounding */
#define MOST(a, b, c) (a * v[0] + b * v[1] + c * v[2] + (fabsf(a * e[0][0] + b * e[0][1] + c * e[0][2]) + fabsf(a * e[1][0] + b * e[1][1] + c * e[1][2]) \
        + fabsf(a * e[2][0] + b * e[2][1] + c * e[2][2])) * 1.0001f + (fabsf(a * v[0]) + fabsf(b * v[1]) + fabsf(c * v[2])) * 1e-5f)
        if (MOST(0, 0, 1) < vw.nz) o |= ONEAR;
        if (MOST(0, 0, -1) < -vw.fz) o |= OFAR;
        if (MOST(vw.ax, 0, -vw.x0) < 0) o |= OL;
        if (MOST(-vw.ax, 0, vw.x1) < 0) o |= OR;
        if (MOST(0, vw.ay, -vw.y0) < 0) o |= OT;
        if (MOST(0, -vw.ay, vw.y1) < 0) o |= OB;
        if (o) { for (i = 0; i < n; i++) OUT(&b[i]) = o; return vp.out = o; }
        vp.near = -MOST(0, 0, -1) < vw.nz;
#undef MOST
        for (i = 0; i < 3; i++) len += sqrtf(e[i][0] * e[i][0] + e[i][1] * e[i][1] + e[i][2] * e[i][2]);
    }
    if (ls && nofs) for (i = 0; i < ls->lLightMax && i < 8; i++) {
        const CNK_LIGHT *l = &ls->pLightTop[i];
        if (!l->ulState) continue;
        if (l->ulMode && n >= 8) {
            float x = l->fCx - v[0], y = l->fCy - v[1], z = l->fCz - v[2];
            r = sqrtf(x * x + y * y + z * z) * 0.9999f - len;
            if (r > 0 && r * r >= l->fFarRR) continue;
        }
        lit.on[lit.n++] = *l;
    }
    if (lit.n) {                                        /* a turn and a move only: lights can come to the vertices */
#define D(a, b) (M[a] * M[b] + M[a + 1] * M[b + 1] + M[a + 2] * M[b + 2])
        lit.rigid = fabsf(D(0, 0) - 1) < 3e-4f && fabsf(D(4, 4) - 1) < 3e-4f && fabsf(D(8, 8) - 1) < 3e-4f && fabsf(D(0, 4)) < 3e-4f && fabsf(D(0, 8)) < 3e-4f && fabsf(D(4, 8)) < 3e-4f;
#undef D
    }
    vp.out = 0; vp.wait = 1;
    return 0;
}

CHUNK_HEAD *njCnkCvVn(CHUNK_HEAD *c)
{
    unsigned short *h = (unsigned short *)&c[1]; float *p = (float *)&c[2];
    vertices(&pNaCnkVerBufTop[h[0]], p, h[1], 6, 3);
    return (CHUNK_HEAD *)(p + h[1] * 6);
}
CHUNK_HEAD *njCnkCvVnPs2(CHUNK_HEAD *c)
{
    unsigned short *h = (unsigned short *)&c[1]; float *p = (float *)&c[2] + 14;
    Vu0ClipFlag = vertices(&pNaCnkVerBufTop[h[0]], p, h[1], 8, 4);
    return (CHUNK_HEAD *)(p + h[1] * 8);
}

static VU1_STRIP_BUF mix(const VU1_STRIP_BUF *a, const VU1_STRIP_BUF *b, float t)
{
    VU1_STRIP_BUF r = *a;
#define M(f) r.f = a->f + (b->f - a->f) * t
    M(fVx); M(fVy); M(fIr); M(fIg); M(fIb); M(fA); M(fFog); M(fNz);
#undef M
    r.fVz = vw.nz * 1.0001f; place(&r);
    return r;
}

/* the part of a triangle in front of the near plane */
static void cut(const SV *t, RDKey k, int sorted, int bin, float ox, float oy)
{
    VU1_STRIP_BUF made[2]; SV out[4]; int n = 0, m = 0, base = rd_nv;
    for (int i = 0; i < 3; i++) {
        const SV *a = &t[i], *b = &t[(i + 1) % 3]; float za = a->b->fVz - vw.nz, zb = b->b->fVz - vw.nz;
        if (za >= 0) out[n++] = *a;
        if ((za >= 0) != (zb >= 0) && m < 2) {
            float s = za / (za - zb);
            made[m] = mix(a->b, b->b, s); out[n++] = (SV){ &made[m], a->u + (b->u - a->u) * s, a->v + (b->v - a->v) * s }; m++;
        }
    }
    if (n < 3 || rd_nv + n > RD_VMAX) return;
    for (int i = 0; i < n; i++) put(rd_vb + base + i, &out[i], ox, oy);
    rd_nv += n;
    uint32_t *o = sorted ? rd_sorted(k, (n - 2) * 3, bin) : rd_opaque(k, (n - 2) * 3);
    for (int i = 2; i < n; i++) { *o++ = base; *o++ = base + i - 1; *o++ = base + i; }
}

enum { SINGLE = 1, EACH = 2, PRIO = 4, FLAT = 8 };

static struct { RDKey k; int sorted; } key;            /* of the strips that follow */

/* a strip's vertices; whether it is one that needs the doubling */
static int put_strip(RV *o, const SV *s, int n, float ox, float oy)
{
    colour_one(col.tex ? RD_ONE : 1); brightest = 0; put_all(o, s, n, ox, oy);
    if (!col.tex || (brightest < 256 && RD_ONE > 1)) return 0;
    colour_one(1); put_all(o, s, n, ox, oy);
    return RD_BRIGHT;
}
static void key_mode(u_long prim) { key.k = cvx_key(prim, &key.sorted, fVu1AlphaRatio >= 127); }

static void strip(const SV *s, int n, int how)
{
    static uint8_t side[16384]; const unsigned skip = how & SINGLE ? 127 : 63;       /* bit 6: turned away */
    rd_rewind();
    int i, sorted = key.sorted, near = 0, base = rd_nv, made = 0, bin = 0, each; unsigned all = 127, any = 0; float ox = fVu1OffsetX - 1728.0f, oy = fVu1OffsetY - 1808.0f, sum = 0;
    if (n < 3 || rd_nv + n > RD_VMAX) return;
    for (i = 0; i < n; i++) { unsigned o = side[i] = OUT(s[i].b); all &= o; any |= o; }
    if (all & skip) return;
    near = any & ONEAR;
    RDKey k = key.k;
    if ((how & PRIO) && Ps2_albinoid_flag) sorted = 0;
    if (sorted) {
        if (how & PRIO) sum = Ps2AddPrimPrio;
        else {
            for (i = 0; i < n; i++) { float z = -rd_zb * s[i].b->fIz - rd_za; sum += !(z > 0) ? 0 : z > 65534.0f ? 65534.0f : z; }
            sum /= n;
        }
        bin = cvx_bin(sum);
    }
    k.s.flags |= put_strip(rd_vb + base, s, n, ox, oy);
    rd_nv += n;
    each = sorted && (how & EACH) && ViewType < 3 && n > 3;
    uint32_t *o = each || near ? NULL : sorted ? rd_sorted(k, (n - 2) * 3, bin) : rd_opaque(k, (n - 2) * 3);
    if (!each && !(any & skip) && !(how & FLAT)) { for (i = 0; i < n - 2; i++, o += 3) o[0] = base + i, o[1] = base + i + 1, o[2] = base + i + 2; return; }
    for (i = 2; i < n; i++) {
        if (side[i - 2] & side[i - 1] & side[i] & skip) continue;
        if (each) {
            float z0 = s[i - 2].b->fIz, z1 = s[i - 1].b->fIz, z2 = s[i].b->fIz, m;
            if (ViewType == 0) { m = z0 < z1 ? z0 : z1; if (z2 < m) m = z2; }
            else if (ViewType == 1) m = (z0 + z1 + z2) * (1.0f / 3);
            else { m = z0 > z1 ? z0 : z1; if (z2 > m) m = z2; }
            m = -rd_zb * m - rd_za; bin = cvx_bin(m < 0 ? 0 : m > 65534.0f ? 65534.0f : m);
        }
        if (near && ((side[i - 2] | side[i - 1] | side[i]) & ONEAR)) { cut(&s[i - 2], k, sorted, bin, ox, oy); continue; }
        if (each || near) o = sorted ? rd_sorted(k, 3, bin) : rd_opaque(k, 3);
        o[0] = base + i - 2; o[1] = base + i - 1; o[2] = base + i;
        if (how & FLAT) {
            RV *w = rd_vb + rd_nv;
            if (rd_nv + 3 <= RD_VMAX) { w[0] = rd_vb[o[0]]; w[1] = rd_vb[o[1]]; w[2] = rd_vb[o[2]]; w[0].c = w[1].c = w[2].c; o[0] = rd_nv; o[1] = rd_nv + 1; o[2] = rd_nv + 2; rd_nv += 3; }
        }
        o += 3; made++;
    }
    if (!each && !near && made < n - 2) rd_trim((n - 2 - made) * 3);
}

#include "cnk_mesh.h"

/* a chunk of strips: indices, and u, v in units of uv when textured */
static CHUNK_HEAD *strips(CHUNK_HEAD *c, float uv)
{
    extern void cvx_late_model(void); cvx_late_model();
    static SV s[16384]; unsigned short *p = (unsigned short *)&c[1]; int fl = ulNaCnkFlagConstAttr ? ucNaCnkAttr : c->ucHeadBits, how = 0, next, cnt, fn, tex = uv != 0;
    u_long prim = ((u_long)0x12 << 48) | (tex ? (u_long)1 << 51 : 0);    /* a strip, with fog */
    unsigned mode = (fl & 0x18) | ulCnkCurrentDrawMode;
    if (fl & 8) prim |= (u_long)1 << 53;
    if (fl & 0x20) how |= FLAT; else prim |= (u_long)1 << 50;
    if ((mode & 4) && (mode & 0x18) == 0x18) how |= EACH;
    else if ((mode & 3) >= 2 && !(mode & 0x10)) how |= SINGLE;
    if (ulNaCnkFlagConstMaterial) { vu1SetDiffuseMaterial(&NaCnkConstantMaterial); vu1SetAlphaRatio(fNaCnkConstantA); fn = 1; }
    else {
        vu1SetDiffuseMaterial(tex ? pNaCnkCrntLighting->pDiffuse : &NaCnkDiffuseMaterial);
        if (tex) vu1SetSpeculaMaterial(pNaCnkCrntLighting->pSpecula);
        vu1SetAmbient(pNaCnkCrntLighting->pAmbient);
        vu1SetAlphaRatio(fNaCnkAlphaMaterial);
        fn = tex ? uspCnkCrntTexColCalcTbl[fl & 7] : usCnkCsPolColorCalcFunc[fl & 7];
    }
    if (vp.out) return end_of(c);
    next = *p >> 14 & 3; cnt = *p++ & 0x3FFF;
    rd_za = Ps2_zbuff_a; rd_zb = Ps2_zbuff_b;
    colour_mode(fn, tex, 1); key_mode(prim);
    static int on_sorted = -1; if (on_sorted < 0) on_sorted = !(getenv("CVX_SORTMESH") && getenv("CVX_SORTMESH")[0] == '0');
    if (!(key.sorted && (!on_sorted || ((how & EACH) && ViewType < 3))) && !(how & FLAT) && fn && fused(c, uv, how)) return end_of(c);
    worked_out();
    for (; cnt; cnt--) {
        int n = (short)*p++, i; if (n < 0) n = -n;
        if (n > 16384) break;
        for (i = 0; i < n; i++) {
            const VU1_STRIP_BUF *b = s[i].b = &pNaCnkVerBufTop[*p++];
            __builtin_prefetch(b); __builtin_prefetch(&b->fVx);
            if (tex) { s[i].u = *p++ * uv; s[i].v = *p++ * uv; }
            else if (i >= 2) p += next;
        }
        strip(s, n, how);
    }
    return (CHUNK_HEAD *)p;
}
CHUNK_HEAD *njCnkCs(CHUNK_HEAD *c) { return strips(c, 0); }
CHUNK_HEAD *njCnkCsUvn(CHUNK_HEAD *c) { return strips(c, 0.003921569f); }
CHUNK_HEAD *njCnkCsUvh(CHUNK_HEAD *c) { return strips(c, 0.0009775171f); }

/* ---- strips the effects build themselves */

void vu1RotTransStripBuf(NJS_MATRIX *m, NJS_VECTOR *v, VU1_STRIP_BUF *b)
{
    njCalcPoint(m, v, (NJS_POINT3 *)&b->fVx);
    b->fIz = b->fVz != 0 ? 1.0f / b->fVz : 3e38f;
    float z = fVu1Projection * b->fIz;
    b->fSx = fVu1AspectW * (b->fVx * z); b->fSy = fVu1AspectH * (b->fVy * z);
    b->fFog = njCalcFogPowerEx(b->fIz);
}
static void own(u_long prim, VU1_STRIP_BUF *b, int n, int fn, int how)
{
    static SV s[1024];
    if (n > 1024) n = 1024;
    view_now(); rd_za = Ps2_zbuff_a; rd_zb = Ps2_zbuff_b;
    for (int i = 0; i < n; i++) { float x = b[i].fSx, y = b[i].fSy; place(&b[i]); if (b[i].fNz > 0) OUT(&b[i]) |= AWAY; if (b[i].fVz >= vw.nz) { b[i].fSx = x; b[i].fSy = y; } s[i] = (SV){ &b[i], b[i].fU, b[i].fV }; }
    colour_mode(fn & 15, (prim >> 51) & 1, (prim >> 52) & 1);
    key_mode(prim); strip(s, n, how);
}
void vu1DrawTriangleStripTransDouble(u_long prim, VU1_STRIP_BUF *b, unsigned short n, unsigned short fn) { own(prim, b, n, fn, 0); }
void vu1DrawTriangleStripTransDoubleI(u_long prim, VU1_STRIP_BUF *b, unsigned short n, unsigned short fn) { own(prim, b, n, fn, EACH); }
void vu1DrawTriangleStripTransDouble1P(u_long prim, VU1_STRIP_BUF *b, unsigned short n, unsigned short fn)
{
    float z = 0; for (int i = 0; i < n; i++) z += b[i].fVz;
    Ps2AddPrimPrio = z / n;                             /* the mean distance itself, as the original has it */
    own(prim, b, n, fn, PRIO);
}

/* ---------------------------------------------------------------- shadow volumes */

CHUNK_HEAD *njCnkCvVMod(CHUNK_HEAD *c)
{
    unsigned short *h = (unsigned short *)&c[1]; float *p = (float *)&c[2]; VU1_STRIP_BUF *b = &pNaCnkVerBufTop[h[0]];
    view_now(); lit.n = 0; vp.wait = 0; xM = *pNaMatMatrixStuckPtr; transform(b, p, h[1], 3, 0);     /* all of them: a shadow reaches into the view from outside */
    Ps2_shadow_z = 0;
    for (int i = 0; i < h[1]; i++) if (b[i].fVz < 1.0f) Ps2_shadow_z = 1;
    return (CHUNK_HEAD *)(p + h[1] * 3);
}
extern float cvx_vol[4];
CHUNK_HEAD *njCnkCoP3(CHUNK_HEAD *c)
{
    unsigned short *p = (unsigned short *)&c[1]; int next = *p >> 14 & 3, n = *p & 0x3FFF; float *bb = Ps2_shadow_vec, fog = 255; rd_rewind();
    RDKey k = { .s = { 0, RD_NOZW, 0, 0 } };
    rd_za = Ps2_zbuff_a; rd_zb = Ps2_zbuff_b;
    for (p++; n; n--) {
        VU1_STRIP_BUF *v[3]; int i; float f;
        for (i = 0; i < 3; i++) {
            float x, y; v[i] = &pNaCnkVerBufTop[*p++]; x = fNaViwOffsetX + v[i]->fSx; y = fNaViwOffsetY + v[i]->fSy;
            if (x < bb[0]) bb[0] = x; if (y < bb[1]) bb[1] = y; if (x > bb[2]) bb[2] = x; if (y > bb[3]) bb[3] = y;
        }
        p += next; fog = v[2]->fFog;
        f = (v[1]->fSx - v[2]->fSx) * (v[0]->fSy - v[2]->fSy) - (v[0]->fSx - v[2]->fSx) * (v[1]->fSy - v[2]->fSy);
        if (lCnkModClipFace ? f >= 0 : f <= 0) continue;
        if (Ps2_shadow_z || rd_nv + 3 > RD_VMAX) continue;
        uint32_t *o = rd_opaque(k, 3);
        for (i = 0; i < 3; i++) {
            float x = fNaViwOffsetX - 1728 + v[i]->fSx, y = fNaViwOffsetY - 1808 + v[i]->fSy, w = v[i]->fVz;
            rd_vb[rd_nv] = (RV){ x * w, y * w, rd_depth(v[i]->fIz) * w, w, 0, 0, 0xFF000000u, 255 };
            if (x < cvx_vol[0]) cvx_vol[0] = x; if (y < cvx_vol[1]) cvx_vol[1] = y; if (x > cvx_vol[2]) cvx_vol[2] = x; if (y > cvx_vol[3]) cvx_vol[3] = y;
            o[i] = rd_nv++;
        }
    }
    Ps2_shadow_fog = fog;
    return (CHUNK_HEAD *)p;
}
