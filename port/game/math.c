/* C versions of the ps2_NaMath.c functions (trig, square roots, splines). */
#include "../../../ps2/veronica/prog/ps2_NaMath.h"
#include "../../../ps2/veronica/prog/main.h"

static float SinTable[16384];
void _Make_SinTable() { for (int i = 0; i < 16384; i++) SinTable[i] = sinf(0.0000958738f * i); }

Float njSin(Angle n)
{
    float r = SinTable[n & 0x4000 ? 0x3FFF - (n & 0x3FFF) : n & 0x3FFF];
    return n & 0x8000 ? -r : r;
}
Float njCos(Angle n)
{
    float r = SinTable[n & 0x4000 ? n & 0x3FFF : 0x3FFF - (n & 0x3FFF)];
    return !(n & 0x8000) != !(n & 0x4000) ? -r : r;
}
void njSinCos(int a, float *s, float *c) { *s = njSin(a); *c = njCos(a); }
Float njFraction(Float n) { return n - floorf(n); }
Float njSqrt(Float n) { return sqrtf(fabsf(n)); }
Float njInvertSqrt(Float n) { n = sqrtf(fabsf(n)); return n > 0 ? 1.0f / n : 3.4028235e38f; }

void njLinear(Float *i, Float *o, NJS_SPLINE *attr, Float t)
{
    float r[3]; (void)attr;
    for (int k = 0; k < 3; k++) r[k] = i[k] + (i[3 + k] - i[k]) * t;
    memcpy(o, r, sizeof r);
}
void njOverhauserSpline(Float *i, Float *o, NJS_SPLINE *attr, Float t)
{
    float t2 = t * t, t3 = t2 * t, r[3]; (void)attr;
    float a = 2 * t2 - t3 - t, b = 3 * t3 - 5 * t2 + 2, c = 4 * t2 + t - 3 * t3, d = t3 - t2;
    for (int k = 0; k < 3; k++) r[k] = 0.5f * (a * i[k] + b * i[3 + k] + c * i[6 + k] + d * i[9 + k]);
    memcpy(o, r, sizeof r);
}
unsigned int njFactorial(unsigned int n) { unsigned int r = 1; for (; n; n--) r *= n; return r; }
void njBezierSpline(Float *i, Float *o, NJS_SPLINE *attr, Float t)
{
    unsigned int n = *attr->iparam - 1; float all = njFactorial(n), r[3] = { 0, 0, 0 };
    for (unsigned int k = 0; k <= n; k++, i += 3) {
        float f = powf(t, k) * (all / (njFactorial(k) * njFactorial(n - k))) * powf(1.0f - t, n - k);
        for (int c = 0; c < 3; c++) r[c] += f * i[c];
    }
    memcpy(o, r, sizeof r);
}

/* ---- the vector library's calls the game makes, and random numbers */
void sceVu0SubVector(float *r, const float *a, const float *b) { for (int i = 0; i < 4; i++) r[i] = a[i] - b[i]; }
void sceVu0AddVector(float *r, const float *a, const float *b) { for (int i = 0; i < 4; i++) r[i] = a[i] + b[i]; }
void sceVu0ScaleVector(float *r, const float *a, float k) { for (int i = 0; i < 4; i++) r[i] = a[i] * k; }
void sceVu0OuterProduct(float *r, const float *a, const float *b)
{
    float x = a[1] * b[2] - a[2] * b[1], y = a[2] * b[0] - a[0] * b[2], z = a[0] * b[1] - a[1] * b[0];
    r[0] = x; r[1] = y; r[2] = z; r[3] = 0;
}
void sceVu0Normalize(float *r, const float *a)
{
    float l = a[0] * a[0] + a[1] * a[1] + a[2] * a[2], k = l > 0 ? 1.0f / sqrtf(l) : 0;
    for (int i = 0; i < 4; i++) r[i] = a[i] * k;
}
float sceVu0InnerProduct(const float *a, const float *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
void sceVu0ITOF12Vector(float *r, int *a) { for (int i = 0; i < 4; i++) r[i] = a[i] * (1.0f / 4096); }
void sceVu0FTOI0Vector(int *r, const float *a) { for (int i = 0; i < 4; i++) r[i] = (int)a[i]; }

static uint64_t seed = 1;
uint64_t cvx_seed(void) { return seed; }
void cvx_reseed(uint64_t s) { seed = s; }
void cvx_srand(unsigned s) { seed = s; }
int cvx_rand(void) { seed = seed * 6364136223846793005ull + 1; return seed >> 32 & 0x7FFFFFFF; }
