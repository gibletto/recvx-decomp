/* C versions of the ps2_NaMatrix.c VU0 matrix functions.
   Row vectors, translation in the last row. NULL means the top of the matrix stack. */
#include "../../../ps2/veronica/prog/ps2_NaMatrix.h"
#include "../../../ps2/veronica/prog/ps2_NaMath.h"
#include "../../../ps2/veronica/prog/ps2_NaFog.h"
#include "../../../ps2/veronica/prog/ps2_NaView.h"
#include "../../../ps2/veronica/prog/main.h"

int lNaMatIsUnitMatrix, lNaMatMatrixStuckMax, lNaMatMatrixStuckCnt;
NJS_MATRIX *pNaMatMatrixStuckPtr, *pNaMatMatrixStuckTop;
float cvx_cn[16];                       /* the vector unit's constant matrix, vf28 to vf31 */

#define TOP(m) float *restrict M = (m) ? *(m) : *pNaMatMatrixStuckPtr
typedef struct { float v[16]; } mat16;
#define COPY(d, s) (*(mat16 *)(d) = *(const mat16 *)(s))

/* d = a transformed by b, xyz of each row (b's rows are taken through a). d may be a or b. */
#if defined(__ARM_NEON) && !defined(CVX_SCALAR)
#include "../include/vec.h"
static inline void mul34(float *d, const float *a, const float *b)
{
    float32x4_t r[4]; float w[4] = { b[3], b[7], b[11], b[15] };
    for (int i = 0; i < 4; i++) r[i] = cvx_rot(a, vld1q_f32(b + i * 4));
    r[3] = vaddq_f32(r[3], vld1q_f32(a + 12));
    for (int i = 0; i < 4; i++) vst1q_f32(d + i * 4, vld1q_lane_f32(&w[i], r[i], 3));
}
#else
static inline void mul34(float *d, const float *a, const float *b)
{
    float r[12];
    for (int i = 0; i < 4; i++) {
        float x = b[i * 4], y = b[i * 4 + 1], z = b[i * 4 + 2];
        for (int k = 0; k < 3; k++) r[i * 3 + k] = x * a[k] + y * a[4 + k] + z * a[8 + k];
    }
    r[9] += a[12]; r[10] += a[13]; r[11] += a[14];
    for (int i = 0; i < 4; i++) { d[i * 4] = r[i * 3]; d[i * 4 + 1] = r[i * 3 + 1]; d[i * 4 + 2] = r[i * 3 + 2]; d[i * 4 + 3] = b[i * 4 + 3]; }
}
#endif

void njInitMatrix(NJS_MATRIX *m, Sint32 n, Int flag)
{
    pNaMatMatrixStuckTop = pNaMatMatrixStuckPtr = m;
    lNaMatMatrixStuckCnt = 0; lNaMatMatrixStuckMax = n; lNaMatIsUnitMatrix = flag;
}
void njClearMatrix()
{
    lNaMatMatrixStuckCnt = 0; pNaMatMatrixStuckPtr = pNaMatMatrixStuckTop;
    njSetMatrix(NULL, &NaViwViewMatrix);
}
Bool njPushMatrix(NJS_MATRIX *m)
{
    /* one more than the console's test allows would write past the stack's end */
    if (lNaMatMatrixStuckMax - 1 <= lNaMatMatrixStuckCnt) return FALSE;
    NJS_MATRIX *s = m ? m : pNaMatMatrixStuckPtr;
    lNaMatMatrixStuckCnt++; pNaMatMatrixStuckPtr++;
    COPY(pNaMatMatrixStuckPtr, s);
    return TRUE;
}
Bool njPopMatrix(Uint32 n)
{
    int c = lNaMatMatrixStuckCnt - (int)n;
    if (c < 0) return FALSE;
    lNaMatMatrixStuckCnt = c; pNaMatMatrixStuckPtr -= n;
    return TRUE;
}
Bool njPushMatrixEx(void) { return njPushMatrix(NULL); }
Bool njPopMatrixEx(void) { return njPopMatrix(1); }

void njUnitMatrix(NJS_MATRIX *m)
{
    static const mat16 u = {{ 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 }};
    TOP(m); COPY(M, &u);
}
void njUnitTransPortion(NJS_MATRIX *m) { TOP(m); M[12] = M[13] = M[14] = 0; M[15] = 1; }
void njUnitRotPortion(NJS_MATRIX *m)
{
    TOP(m); memset(M, 0, 12 * sizeof(float)); M[0] = M[5] = M[10] = 1;
}
void njGetTranslation(NJS_MATRIX *m, NJS_POINT3 *p) { TOP(m); p->x = M[12]; p->y = M[13]; p->z = M[14]; }
void njSetMatrix(NJS_MATRIX *md, NJS_MATRIX *ms)
{
    const float *s = ms ? *ms : *pNaMatMatrixStuckPtr; TOP(md);
    COPY(M, s);
}
void njGetMatrix(NJS_MATRIX *m) { COPY(m, pNaMatMatrixStuckPtr); }
void njCopyMatrix(NJS_MATRIX *d, NJS_MATRIX *s) { COPY(d, s); }
void njSetMatrixCN(NJS_MATRIX *m) { COPY(cvx_cn, m); }
void njMultiMatrix(NJS_MATRIX *md, NJS_MATRIX *ms) { TOP(md); mul34(M, M, ms ? *ms : *pNaMatMatrixStuckPtr); }
void njMulMatrixCN(NJS_MATRIX *a, NJS_MATRIX *b) { mul34(cvx_cn, *a, b ? *b : *pNaMatMatrixStuckPtr); }

void njTranslate(NJS_MATRIX *m, Float x, Float y, Float z)
{
    TOP(m);
    M[12] += x * M[0] + y * M[4] + z * M[8];
    M[13] += x * M[1] + y * M[5] + z * M[9];
    M[14] += x * M[2] + y * M[6] + z * M[10];
}
void njTranslateV(NJS_MATRIX *m, NJS_VECTOR *v) { njTranslate(m, v->x, v->y, v->z); }
void njTranslateEx(NJS_VECTOR *v) { njTranslate(NULL, v->x, v->y, v->z); }

static inline void rot(float *a, float *b, float s, float c)
{
    for (int i = 0; i < 3; i++) { float p = a[i], q = b[i]; a[i] = c * p + s * q; b[i] = c * q - s * p; }
}
void njRotateX(NJS_MATRIX *m, Angle a) { float s, c; if (!(a & 0xFFFF)) return; TOP(m); njSinCos(a, &s, &c); rot(M + 4, M + 8, s, c); }
void njRotateY(NJS_MATRIX *m, Angle a) { float s, c; if (!(a & 0xFFFF)) return; TOP(m); njSinCos(a, &s, &c); rot(M, M + 8, -s, c); }
void njRotateZ(NJS_MATRIX *m, Angle a) { float s, c; if (!(a & 0xFFFF)) return; TOP(m); njSinCos(a, &s, &c); rot(M, M + 4, s, c); }
void njRotateXYZ(NJS_MATRIX *m, Angle x, Angle y, Angle z) { njRotateZ(m, z); njRotateY(m, y); njRotateX(m, x); }
void njRotXYZ(NJS_MATRIX *m, int x, int y, int z) { njRotateX(m, x); njRotateY(m, y); njRotateZ(m, z); }
void njRotateEx(Angle *ang, Sint32 lv)
{
    if (lv) { njRotateY(NULL, ang[1]); njRotateX(NULL, ang[0]); njRotateZ(NULL, ang[2]); }
    else njRotateXYZ(NULL, ang[0], ang[1], ang[2]);
}
void njRotate(NJS_MATRIX *m, NJS_VECTOR *v, Angle ang)
{
    TOP(m); float s, w, o[12];
    njSinCos((ang & 0xFFFF) / 2, &s, &w);
    s *= njInvertSqrt(v->x * v->x + v->y * v->y + v->z * v->z);
    float x = v->x * s, y = v->y * s, z = v->z * s;
    float ww = w * w, xx = x * x, yy = y * y, zz = z * z;
    const float r[3][3] = {
        { ww + xx - yy - zz, 2 * (x * y + z * w), 2 * (x * z - y * w) },
        { 2 * (x * y - z * w), ww - xx + yy - zz, 2 * (y * z + x * w) },
        { 2 * (x * z + y * w), 2 * (y * z - x * w), ww - xx - yy + zz } };
    memcpy(o, M, sizeof o);
    for (int i = 0; i < 3; i++) for (int k = 0; k < 3; k++)
        M[i * 4 + k] = r[i][0] * o[k] + r[i][1] * o[4 + k] + r[i][2] * o[8 + k];
}
void njScale(NJS_MATRIX *m, Float x, Float y, Float z)
{
    TOP(m); for (int i = 0; i < 3; i++) { M[i] *= x; M[4 + i] *= y; M[8 + i] *= z; }
}
void njScaleV(NJS_MATRIX *m, NJS_VECTOR *v) { njScale(m, v->x, v->y, v->z); }
void njScaleEx(NJS_VECTOR *v) { njScale(NULL, v->x, v->y, v->z); }

void njTransposeMatrix(NJS_MATRIX *m)
{
    TOP(m); float t;
    t = M[1]; M[1] = M[4]; M[4] = t; t = M[2]; M[2] = M[8]; M[8] = t; t = M[6]; M[6] = M[9]; M[9] = t;
}
/* rotation and translation only, as on the console */
Bool njInvertMatrix(NJS_MATRIX *m)
{
    TOP(m); float x = M[12], y = M[13], z = M[14];
    njTransposeMatrix(m);
    M[12] = -(x * M[0] + y * M[4] + z * M[8]);
    M[13] = -(x * M[1] + y * M[5] + z * M[9]);
    M[14] = -(x * M[2] + y * M[6] + z * M[10]);
    return TRUE;
}
/* reflection in a plane; the decompiled listing of this one is incomplete, so this is the plain formula */
void njMirror(NJS_MATRIX *m, NJS_PLANE *pl)
{
    NJS_MATRIX r; float n[3] = { pl->vx, pl->vy, pl->vz };
    float q = njInvertSqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    for (int i = 0; i < 3; i++) n[i] *= q;
    float d = 2 * (pl->px * n[0] + pl->py * n[1] + pl->pz * n[2]);
    njUnitMatrix(&r);
    for (int i = 0; i < 3; i++) for (int k = 0; k < 3; k++) r[i * 4 + k] -= 2 * n[i] * n[k];
    for (int k = 0; k < 3; k++) r[12 + k] = d * n[k];
    njMultiMatrix(m, &r);
}

static inline void point(const float *M, const float *s, float *d)
{
    float x = s[0], y = s[1], z = s[2];
    d[0] = x * M[0] + y * M[4] + z * M[8] + M[12];
    d[1] = x * M[1] + y * M[5] + z * M[9] + M[13];
    d[2] = x * M[2] + y * M[6] + z * M[10] + M[14];
}
void njCalcPoint(NJS_MATRIX *m, NJS_POINT3 *s, NJS_POINT3 *d) { TOP(m); point(M, &s->x, &d->x); }
void njCalcPoint4(NJS_MATRIX *m, NJS_POINT4 *s, NJS_POINT4 *d) { TOP(m); point(M, &s->x, &d->x); }
void njCalcPointCN(NJS_POINT3 *s, NJS_POINT3 *d) { point(cvx_cn, &s->x, &d->x); }
void njCalcPoints(NJS_MATRIX *m, NJS_POINT3 *s, NJS_POINT3 *d, Int n) { TOP(m); for (; n > 0; n--, s++, d++) point(M, &s->x, &d->x); }
void njCalcVector(NJS_MATRIX *m, NJS_VECTOR *s, NJS_VECTOR *d)
{
    TOP(m); float x = s->x, y = s->y, z = s->z;
    d->x = x * M[0] + y * M[4] + z * M[8];
    d->y = x * M[1] + y * M[5] + z * M[9];
    d->z = x * M[2] + y * M[6] + z * M[10];
}
void njAddVector(NJS_VECTOR *d, NJS_VECTOR *s) { d->x += s->x; d->y += s->y; d->z += s->z; }
void njSubVector(NJS_VECTOR *d, NJS_VECTOR *s) { d->x -= s->x; d->y -= s->y; d->z -= s->z; }
Float njScalor2(NJS_VECTOR *v) { return v->x * v->x + v->y * v->y + v->z * v->z; }
Float njScalor(NJS_VECTOR *v) { return sqrtf(njScalor2(v)); }
Float njUnitVector(NJS_VECTOR *v)
{
    float l = njScalor(v);
    if (l > 0) { float q = 1.0f / l; v->x *= q; v->y *= q; v->z *= q; }
    return l;
}
Float njInnerProduct(NJS_VECTOR *a, NJS_VECTOR *b) { return a->x * b->x + a->y * b->y + a->z * b->z; }
Float njOuterProduct(NJS_VECTOR *a, NJS_VECTOR *b, NJS_VECTOR *o)
{
    float x = a->y * b->z - a->z * b->y, y = a->z * b->x - a->x * b->z, z = a->x * b->y - a->y * b->x;
    o->x = x; o->y = y; o->z = z;
    return sqrtf(x * x + y * y + z * z);
}

/* The console divides by zero to a huge number, never to infinity. */
static inline float inv(float z) { return z != 0 ? 1.0f / z : copysignf(3.0e38f, z); }
void njProjectScreen(NJS_MATRIX *m, NJS_POINT3 *p3, NJS_POINT2 *p2)
{
    NJS_POINT3 p;
    njMulMatrixCN(&NaViewScreenMatrix, m); njCalcPointCN(p3, &p);
    float q = _nj_screen_.dist * inv(p.z);
    p2->x = p.x * q + fNaViwOffsetX; p2->y = p.y * q + fNaViwOffsetY;
}
void njPers(NJS_SCRVECTOR *s)
{
    float q = inv(s->z), d = _nj_screen_.dist * q;
    s->x = s->x * d + fNaViwOffsetX; s->y = s->y * d + fNaViwOffsetY; s->iz = q;
}
void njRotTrans(NJS_POINT3 *p, NJS_POINT3 *o) { njMulMatrixCN(&NaViewScreenMatrix, NULL); njCalcPointCN(p, o); }
void njRotTransPers(NJS_POINT3 *p, NJS_SCRVECTOR *s)
{
    njRotTrans(p, (NJS_POINT3 *)s); njPers(s); s->fog = njCalcFogPower(s->z);
}
