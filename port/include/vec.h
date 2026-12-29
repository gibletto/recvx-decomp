/* Vector helpers for the patched game files, with matching NEON and C versions. */
#ifndef CVX_VEC_H
#define CVX_VEC_H
#if defined(__ARM_NEON) && !defined(CVX_SCALAR)
#include <arm_neon.h>
/* three floats read and written, no more: the fourth may be someone else's */
static inline float32x4_t cvx_ld3(const float *p) { return vcombine_f32(vld1_f32(p), vld1_lane_f32(p + 2, vdup_n_f32(0), 0)); }
static inline void cvx_st3(float *d, float32x4_t v) { vst1_f32(d, vget_low_f32(v)); vst1q_lane_f32(d + 2, v, 2); }
static inline float32x4_t cvx_rot(const float *m, float32x4_t p)
{
    float32x4_t r = vmulq_lane_f32(vld1q_f32(m), vget_low_f32(p), 0);
    r = vmlaq_lane_f32(r, vld1q_f32(m + 4), vget_low_f32(p), 1);
    return vmlaq_lane_f32(r, vld1q_f32(m + 8), vget_high_f32(p), 0);
}
static inline void cvx_xf(const float *m, const float *p, float *d) { cvx_st3(d, vaddq_f32(cvx_rot(m, cvx_ld3(p)), vld1q_f32(m + 12))); }
static inline void cvx_xn(const float *m, const float *p, float *d) { cvx_st3(d, cvx_rot(m, cvx_ld3(p))); }
static inline void cvx_mix(float *a, const float *b, float t)
{
    float32x4_t x = cvx_ld3(a); cvx_st3(a, vmlaq_n_f32(x, vsubq_f32(cvx_ld3(b), x), t));
}
/* p between two matrices, t of the way from a to b, without going through memory */
static inline void cvx_xf2(const float *a, const float *b, float t, const float *p, float *d)
{
    float32x4_t v = cvx_ld3(p), x = vaddq_f32(cvx_rot(a, v), vld1q_f32(a + 12)), y = vaddq_f32(cvx_rot(b, v), vld1q_f32(b + 12));
    cvx_st3(d, vmlaq_n_f32(x, vsubq_f32(y, x), t));
}
static inline void cvx_xn2(const float *a, const float *b, float t, const float *p, float *d)
{
    float32x4_t v = cvx_ld3(p), x = cvx_rot(a, v); cvx_st3(d, vmlaq_n_f32(x, vsubq_f32(cvx_rot(b, v), x), t));
}
#else
static inline void cvx_xf(const float *restrict m, const float *restrict p, float *restrict d)
{
    float x = p[0], y = p[1], z = p[2];
    d[0] = x * m[0] + y * m[4] + z * m[8] + m[12];
    d[1] = x * m[1] + y * m[5] + z * m[9] + m[13];
    d[2] = x * m[2] + y * m[6] + z * m[10] + m[14];
}
static inline void cvx_xn(const float *restrict m, const float *restrict p, float *restrict d)
{
    float x = p[0], y = p[1], z = p[2];
    d[0] = x * m[0] + y * m[4] + z * m[8];
    d[1] = x * m[1] + y * m[5] + z * m[9];
    d[2] = x * m[2] + y * m[6] + z * m[10];
}
static inline void cvx_mix(float *a, const float *b, float t) { for (int i = 0; i < 3; i++) a[i] += (b[i] - a[i]) * t; }
static inline void cvx_xf2(const float *a, const float *b, float t, const float *p, float *d) { float e[3]; cvx_xf(a, p, d); cvx_xf(b, p, e); cvx_mix(d, e, t); }
static inline void cvx_xn2(const float *a, const float *b, float t, const float *p, float *d) { float e[3]; cvx_xn(a, p, d); cvx_xn(b, p, e); cvx_mix(d, e, t); }
#endif
#endif
