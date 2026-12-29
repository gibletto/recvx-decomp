/* NEON versions of the transform and lighting loops in cnk.c, four vertices at a time. */
#include <arm_neon.h>
typedef float32x4_t F4;
#define INL static inline __attribute__((always_inline))

INL void turn(F4 *a, F4 *b, F4 *c, F4 *d)
{
    float32x4x2_t t = vtrnq_f32(*a, *b), u = vtrnq_f32(*c, *d);
    *a = vcombine_f32(vget_low_f32(t.val[0]), vget_low_f32(u.val[0])); *b = vcombine_f32(vget_low_f32(t.val[1]), vget_low_f32(u.val[1]));
    *c = vcombine_f32(vget_high_f32(t.val[0]), vget_high_f32(u.val[0])); *d = vcombine_f32(vget_high_f32(t.val[1]), vget_high_f32(u.val[1]));
}
INL F4 recip(F4 v) { F4 e = vrecpeq_f32(v); e = vmulq_f32(e, vrecpsq_f32(v, e)); return vmulq_f32(e, vrecpsq_f32(v, e)); }
INL F4 rsqrt(F4 v) { F4 e = vrsqrteq_f32(v); e = vmulq_f32(e, vrsqrtsq_f32(vmulq_f32(v, e), e)); return vmulq_f32(e, vrsqrtsq_f32(vmulq_f32(v, e), e)); }
INL F4 dot(F4 a, F4 b, F4 c, F4 x, F4 y, F4 z) { return vmlaq_f32(vmlaq_f32(vmulq_f32(a, x), b, y), c, z); }
INL uint32x4_t bit(uint32x4_t m, unsigned b) { return vandq_u32(m, vdupq_n_u32(b)); }

/* Lights as the vertices see them. Nearly every model is only turned and moved, and then the lights are turned back into its own
   space instead of each normal and position into the view's (own); ND lights from far away come first, then NP near ones. */
typedef struct { F4 r[4]; int nd, np, own, fog; float fs, fe; struct { float x, y, z, r, g, b, k, far; } l[8]; } XF4;

/* what the lights give four vertices */
INL void lights(const XF4 *x, F4 nx, F4 ny, F4 W, F4 px, F4 py, F4 pz, F4 *R, F4 *G, F4 *B)
{
        int i, n = x->nd + x->np; F4 r, g, bl;
        r = g = bl = vdupq_n_f32(0);
        for (i = 0; i < x->nd; i++) {
            const F4 L = vld1q_f32(&x->l[i].x), C = vld1q_f32(&x->l[i].g); const float32x2_t l0 = vget_low_f32(L), l1 = vget_high_f32(L), k = vget_low_f32(C);
            F4 d = vmaxq_f32(vmlaq_lane_f32(vmlaq_lane_f32(vmulq_lane_f32(nx, l0, 0), ny, l0, 1), W, l1, 0), vdupq_n_f32(0));
            r = vmlaq_lane_f32(r, d, l1, 1); g = vmlaq_lane_f32(g, d, k, 0); bl = vmlaq_lane_f32(bl, d, k, 1);
        }
        for (; i < n; i++) {
            const F4 L = vld1q_f32(&x->l[i].x), C = vld1q_f32(&x->l[i].g); const float32x2_t l1 = vget_high_f32(L), k = vget_low_f32(C), h = vget_high_f32(C);
            F4 lx = vsubq_f32(vdupq_lane_f32(vget_low_f32(L), 0), px), ly = vsubq_f32(vdupq_lane_f32(vget_low_f32(L), 1), py), lz = vsubq_f32(vdupq_lane_f32(l1, 0), pz);
            F4 rr = dot(lx, ly, lz, lx, ly, lz), d = dot(nx, ny, W, lx, ly, lz), e = vrsqrteq_f32(rr); uint32x4_t m = vcltq_f32(rr, vdupq_lane_f32(h, 1));
            e = vmulq_f32(e, vrsqrtsq_f32(vmulq_f32(rr, e), e));                       /* one step: 16 bits, for colours of 8 */
            d = vmulq_f32(vmaxq_f32(d, vdupq_n_f32(0)), vmulq_f32(e, vminq_f32(vdupq_n_f32(1), vmulq_lane_f32(vmulq_f32(e, e), h, 0))));
            d = vreinterpretq_f32_u32(vandq_u32(vreinterpretq_u32_f32(d), m));
            r = vmlaq_lane_f32(r, d, l1, 1); g = vmlaq_lane_f32(g, d, k, 0); bl = vmlaq_lane_f32(bl, d, k, 1);
        }
        *R = r; *G = g; *B = bl;
}

/* four vertices from p[0..3], normals at +nofs; returns what sides all four are outside of */
INL uint32x4_t four(VU1_STRIP_BUF *b, const float *const *p, int nofs, const XF4 *x, int own)
{
    F4 X = vld1q_f32(p[0]), Y = vld1q_f32(p[1]), Z = vld1q_f32(p[2]), W = vld1q_f32(p[3]), vx, vy, vz, q, sx, sy, f, nx, ny, nz, r, g, bl, X1, Y1; uint32x4_t o;
    const float32x2_t a0 = vget_low_f32(x->r[0]), a1 = vget_low_f32(x->r[1]), a2 = vget_low_f32(x->r[2]), a3 = vget_low_f32(x->r[3]);
    const float32x2_t c0 = vget_high_f32(x->r[0]), c1 = vget_high_f32(x->r[1]), c2 = vget_high_f32(x->r[2]), c3 = vget_high_f32(x->r[3]);
    turn(&X, &Y, &Z, &W);
    vx = vmlaq_lane_f32(vmlaq_lane_f32(vmlaq_lane_f32(vdupq_lane_f32(a3, 0), X, a0, 0), Y, a1, 0), Z, a2, 0);
    vy = vmlaq_lane_f32(vmlaq_lane_f32(vmlaq_lane_f32(vdupq_lane_f32(a3, 1), X, a0, 1), Y, a1, 1), Z, a2, 1);
    vz = vmlaq_lane_f32(vmlaq_lane_f32(vmlaq_lane_f32(vdupq_lane_f32(c3, 0), X, c0, 0), Y, c1, 0), Z, c2, 0);
    q = vminq_f32(recip(vz), vdupq_n_f32(3e38f));
    X1 = vmulq_n_f32(vx, vw.ax); Y1 = vmulq_n_f32(vy, vw.ay); sx = vmulq_f32(X1, q); sy = vmulq_f32(Y1, q);
    o = vorrq_u32(bit(vcltq_f32(vz, vdupq_n_f32(vw.nz)), ONEAR), bit(vcgtq_f32(vz, vdupq_n_f32(vw.fz)), OFAR));
    o = vorrq_u32(o, vorrq_u32(bit(vcltq_f32(X1, vmulq_n_f32(vz, vw.x0)), OL), bit(vcgtq_f32(X1, vmulq_n_f32(vz, vw.x1)), OR)));
    o = vorrq_u32(o, vorrq_u32(bit(vcltq_f32(Y1, vmulq_n_f32(vz, vw.y0)), OT), bit(vcgtq_f32(Y1, vmulq_n_f32(vz, vw.y1)), OB)));
    f = vdupq_n_f32(255.0f);
    if (x->fog) f = vmaxq_f32(vdupq_n_f32(0), vminq_f32(f, vmulq_n_f32(vsubq_f32(vdupq_n_f32(x->fe), vz), x->fs)));
    if (nofs) {
        F4 px = own ? X : vx, py = own ? Y : vy, pz = own ? Z : vz;
        X = vld1q_f32(p[0] + nofs); Y = vld1q_f32(p[1] + nofs); Z = vld1q_f32(p[2] + nofs); W = vld1q_f32(p[3] + nofs);
        turn(&X, &Y, &Z, &W);
        nz = vmlaq_lane_f32(vmlaq_lane_f32(vmulq_lane_f32(X, c0, 0), Y, c1, 0), Z, c2, 0);
        /* the marks and the place on the screen go out here: fewer values to keep through the lights */
        { uint32x4_t m = vorrq_u32(o, bit(vcgtq_f32(nz, vdupq_n_f32(0)), AWAY));
          vst1q_lane_u32(&OUT(&b[0]), m, 0); vst1q_lane_u32(&OUT(&b[1]), m, 1); vst1q_lane_u32(&OUT(&b[2]), m, 2); vst1q_lane_u32(&OUT(&b[3]), m, 3); }
        if (own) { nx = X; ny = Y; W = Z; }
        else {
            nx = vmlaq_lane_f32(vmlaq_lane_f32(vmulq_lane_f32(X, a0, 0), Y, a1, 0), Z, a2, 0);
            ny = vmlaq_lane_f32(vmlaq_lane_f32(vmulq_lane_f32(X, a0, 1), Y, a1, 1), Z, a2, 1); W = nz;
        }
        turn(&vx, &vy, &vz, &f); turn(&sx, &sy, &q, &nz);
        vst1q_f32(&b[0].fVx, vx); vst1q_f32(&b[0].fSx, sx); vst1q_f32(&b[1].fVx, vy); vst1q_f32(&b[1].fSx, sy);
        vst1q_f32(&b[2].fVx, vz); vst1q_f32(&b[2].fSx, q); vst1q_f32(&b[3].fVx, f); vst1q_f32(&b[3].fSx, nz);
        lights(x, nx, ny, W, px, py, pz, &r, &g, &bl);
        float32x4x3_t c = { { r, g, bl } };
        vst3q_lane_f32(&b[0].fIr, c, 0); vst3q_lane_f32(&b[1].fIr, c, 1); vst3q_lane_f32(&b[2].fIr, c, 2); vst3q_lane_f32(&b[3].fIr, c, 3);
        return o;
    }
    nz = vdupq_n_f32(0); turn(&vx, &vy, &vz, &f); turn(&sx, &sy, &q, &nz);
    vst1q_f32(&b[0].fVx, vx); vst1q_f32(&b[0].fSx, sx); vst1q_f32(&b[1].fVx, vy); vst1q_f32(&b[1].fSx, sy);
    vst1q_f32(&b[2].fVx, vz); vst1q_f32(&b[2].fSx, q); vst1q_f32(&b[3].fVx, f); vst1q_f32(&b[3].fSx, nz);
    vst1q_lane_u32(&OUT(&b[0]), o, 0); vst1q_lane_u32(&OUT(&b[1]), o, 1); vst1q_lane_u32(&OUT(&b[2]), o, 2); vst1q_lane_u32(&OUT(&b[3]), o, 3);
    return o;
}

INL uint32x4_t run4(VU1_STRIP_BUF *b, const float *p, int n, int stride, int nofs, const XF4 *x, int own)
{
    const float *a[4]; uint32x4_t all = vdupq_n_u32(63); int i;
    for (; n >= 4; n -= 4, b += 4, p += stride * 4) {
        a[0] = p; a[1] = p + stride; a[2] = a[1] + stride; a[3] = a[2] + stride;
        __builtin_prefetch(p + stride * 8); __builtin_prefetch(b + 6, 1); __builtin_prefetch(b + 7, 1);
        all = vandq_u32(all, four(b, a, nofs, x, own));
    }
    if (n) {
        VU1_STRIP_BUF t[4];
        for (i = 0; i < 4; i++) a[i] = p + stride * (i < n ? i : n - 1);
        memcpy(t, b, n * sizeof *t); all = vandq_u32(all, four(t, a, nofs, x, own)); memcpy(b, t, n * sizeof *t);
    }
    return all;
}

static void setup(XF4 *X)
{
    const float *M = xM; int i, far;
    for (i = 0; i < 4; i++) X->r[i] = vld1q_f32(M + i * 4);
    X->nd = X->np = 0; X->own = lit.rigid;
    for (far = 1; far >= 0; far--) for (i = 0; i < lit.n; i++) {
        const CNK_LIGHT *l = &lit.on[i]; float k = l->ulMode ? 1 : l->fI, cx = l->fCx, cy = l->fCy, cz = l->fCz; int j = X->nd + X->np;
        if (far != !l->ulMode) continue;
        if (l->ulMode) X->np++; else X->nd++;
        if (X->own) {
            if (l->ulMode) { cx -= M[12]; cy -= M[13]; cz -= M[14]; }
            X->l[j].x = M[0] * cx + M[1] * cy + M[2] * cz; X->l[j].y = M[4] * cx + M[5] * cy + M[6] * cz; X->l[j].z = M[8] * cx + M[9] * cy + M[10] * cz;
        } else { X->l[j].x = cx; X->l[j].y = cy; X->l[j].z = cz; }
        X->l[j].r = l->fR * k; X->l[j].g = l->fG * k; X->l[j].b = l->fB * k; X->l[j].k = l->fNearRR; X->l[j].far = l->fFarRR;
    }
    /* the game's fog table is a straight line in distance; only fog towards black is ours, the driver does the rest */
    X->fog = ulNaFogState && rd_fog_black; X->fe = fNaFogFar; X->fs = fNaFogNear > fNaFogFar / 256 ? 255.0f / (fNaFogFar - fNaFogNear) : 255.0f / fNaFogFar;
}

static unsigned transform4(VU1_STRIP_BUF *b, const float *p, int n, int stride, int nofs)
{
    XF4 x; uint32x4_t all;
    if (n <= 0) return 63;
    setup(&x);
    if (!nofs) all = run4(b, p, n, stride, 0, &x, 0);
    else if (x.own) all = run4(b, p, n, stride, nofs, &x, 1);
    else all = run4(b, p, n, stride, nofs, &x, 0);
    uint32x2_t w = vand_u32(vget_low_u32(all), vget_high_u32(all));
    return vget_lane_u32(w, 0) & vget_lane_u32(w, 1);
}

INL F4 c01q(F4 v) { return vminq_f32(vmaxq_f32(v, vdupq_n_f32(0)), vdupq_n_f32(1)); }
INL F4 p17q(F4 v) { F4 a = vmulq_f32(v, v); a = vmulq_f32(a, a); a = vmulq_f32(a, a); a = vmulq_f32(a, a); return vmulq_f32(a, v); }
INL F4 shade(F4 I, int fn, F4 D, F4 S, F4 A)
{
    const F4 one = vdupq_n_f32(1), full = vdupq_n_f32(128 * col.one); F4 c, j;
    switch (fn) {
    case 0: c = vmulq_f32(I, vsetq_lane_f32(512, full, 3)); break;
    case 1: c = D; break;
    case 2: c = full; break;
    case 3: c = vmulq_f32(c01q(I), D); break;
    case 4: c = vmulq_f32(c01q(vaddq_f32(I, A)), D); break;
    case 5: c = vmlaq_f32(vmulq_f32(c01q(I), D), c01q(vsubq_f32(I, one)), S); break;
    case 6: c = vmlaq_f32(vmulq_f32(c01q(I), D), c01q(vsubq_f32(vaddq_f32(I, A), one)), S); break;
    case 7: c = vmlaq_f32(vmulq_f32(c01q(I), D), c01q(p17q(I)), S); break;
    case 8: c = vmlaq_f32(vmulq_f32(c01q(vaddq_f32(I, A)), D), c01q(vsubq_f32(I, one)), S); break;
    case 9: j = vaddq_f32(I, A); c = vmlaq_f32(vmulq_f32(c01q(j), D), c01q(vsubq_f32(j, one)), S); break;
    default: j = vaddq_f32(I, A); c = vmlaq_f32(vmulq_f32(c01q(j), D), c01q(p17q(j)), S); break;
    }
    return c;
}
INL void puts4(RV *o, const SV *s, int n, float ox, float oy, int fn, int fogmul)
{
    const F4 D = { col.D[0], col.D[1], col.D[2], 0 }, S = { col.S[0], col.S[1], col.S[2], 0 }, A = { col.A[0], col.A[1], col.A[2], 0 };
    const float32x2_t oxy = { ox, oy }, us = { col.tex ? col.t->us : 0, col.tex ? col.t->vs : 0 }, uo = { col.tex ? col.t->uo : 0, col.tex ? col.t->vo : 0 };
    const float32x2_t za = vdup_n_f32(-rd_za), zb = vdup_n_f32(-rd_zb), top = vdup_n_f32(65534.0f), step = vdup_n_f32(-1.0f / 65535.0f);
    const uint32x2_t rgb = vdup_n_u32(fn ? 0xFFFFFF : 0xFFFFFFFF), alpha = vdup_n_u32(fn ? col.a : 0);
#define CORNER(N, s) \
        const VU1_STRIP_BUF *b##N = (s)->b; F4 P##N = vld1q_f32(&b##N->fSx), I##N = vld1q_f32(&b##N->fIr), c##N, V##N = vld1q_f32(&b##N->fVx), m##N; \
        const float32x2_t t##N = vld1_f32(&(s)->u); float32x2_t z##N, w##N = vget_high_f32(V##N);
    F4 most = vdupq_n_f32(0);
    /* two corners at a time, a step of each in turn: one alone leaves the A9 waiting for every result */
    for (; n >= 2; n -= 2, s += 2, o += 2) {
        CORNER(0, s) CORNER(1, s + 1)
        __builtin_prefetch(o + 4, 1);
#define BOTH(f) f(0) f(1)
#define ZED(N) z##N = vmin_f32(vmax_f32(vmla_lane_f32(za, zb, vget_high_f32(P##N), 0), vdup_n_f32(0)), top);
#define ZE2(N) z##N = vmla_f32(vdup_n_f32(1), vcvt_f32_s32(vcvt_s32_f32(z##N)), step);
#define POS(N) P##N = vmulq_lane_f32(vcombine_f32(vadd_f32(vget_low_f32(P##N), oxy), vtrn_f32(z##N, vdup_n_f32(1)).val[0]), w##N, 0);
#define FOGM(N) m##N = vmulq_lane_f32(vdupq_n_f32(1.0f / 255), w##N, 1);
#define FOGA(N) if (!fn) m##N = vsetq_lane_f32(1, m##N, 3);
#define FOGC(N) c##N = vmulq_f32(c##N, m##N);
#define COL(N) c##N = shade(I##N, fn, D, S, A);
        BOTH(ZED) BOTH(COL) BOTH(ZE2)
        if (fogmul) { BOTH(FOGM) BOTH(FOGA) BOTH(FOGC) }
        most = vmaxq_f32(most, vmaxq_f32(c0, c1));
        BOTH(POS)
        const float32x2_t uv0 = vmla_f32(uo, t0, us), uv1 = vmla_f32(uo, t1, us);
        uint32x2_t w = vreinterpret_u32_u8(vqmovn_u16(vcombine_u16(vqmovun_s32(vcvtq_s32_f32(c0)), vqmovun_s32(vcvtq_s32_f32(c1)))));
        w = vorr_u32(vand_u32(w, rgb), alpha);
        vst1q_f32(&o[0].x, P0); vst1_f32(&o[0].u, uv0); vst1_lane_u32(&o[0].c, w, 0);
        vst1q_f32(&o[1].x, P1); vst1_f32(&o[1].u, uv1); vst1_lane_u32(&o[1].c, w, 1);
    }
    if (n) {
        const VU1_STRIP_BUF *b = s->b; F4 P = vld1q_f32(&b->fSx), I = vld1q_f32(&b->fIr), c; float32x2_t iz = vdup_lane_f32(vget_high_f32(P), 0), z;
        z = vmin_f32(vmax_f32(vmla_f32(za, zb, iz), vdup_n_f32(0)), top);
        z = vmla_f32(vdup_n_f32(1), vcvt_f32_s32(vcvt_s32_f32(z)), step);
        vst1q_f32(&o->x, vmulq_n_f32(vcombine_f32(vadd_f32(vget_low_f32(P), oxy), vtrn_f32(z, vdup_n_f32(1)).val[0]), b->fVz));
        vst1_f32(&o->u, vmla_f32(uo, vld1_f32(&s->u), us));
        c = shade(I, fn, D, S, A);
        if (fogmul) { F4 m = vmulq_n_f32(vdupq_lane_f32(vld1_dup_f32(&b->fFog), 0), 1.0f / 255); if (!fn) m = vsetq_lane_f32(1, m, 3); c = vmulq_f32(c, m); }
        most = vmaxq_f32(most, c);
        uint32x2_t w = vreinterpret_u32_u8(vqmovn_u16(vcombine_u16(vqmovun_s32(vcvtq_s32_f32(c)), vdup_n_u16(0))));
        vst1_lane_u32(&o->c, vorr_u32(vand_u32(w, rgb), alpha), 0);
    }
    float32x2_t h = vpmax_f32(vget_low_f32(most), vdup_lane_f32(vget_high_f32(most), 0)); h = vpmax_f32(h, h); brightest = vget_lane_f32(h, 0);
}
static void put_all(RV *o, const SV *s, int n, float ox, float oy)
{
#define F(k) case k: if (col.fogmul) puts4(o, s, n, ox, oy, k, 1); else puts4(o, s, n, ox, oy, k, 0); break;
    switch (col.fn) { F(0) F(1) F(2) F(3) F(4) F(5) F(6) F(7) F(8) F(9) default: if (col.fogmul) puts4(o, s, n, ox, oy, 10, 1); else puts4(o, s, n, ox, oy, 10, 0); }
#undef F
}

/* From the game's vertices to the stream, four at a time (cnk_mesh.h): place, lights, colours. The colours of all modes but 0 are one sum:
   (light + a1, cut to 0..1) x D, and with a highlight + (light + a2, or the 17th power of light + a3, cut) x S. */
INL uint32x4_t fuse4(RV *o, uint32_t *side, const uint16_t *idx, const float *uv, int n, float ox, float oy, const XF4 *x, int own, F4 *mostp, int mode, uint32_t *cols, int turned)
{
    const float32x2_t a0 = vget_low_f32(x->r[0]), a1 = vget_low_f32(x->r[1]), a2 = vget_low_f32(x->r[2]), a3 = vget_low_f32(x->r[3]);
    const float32x2_t c0 = vget_high_f32(x->r[0]), c1 = vget_high_f32(x->r[1]), c2 = vget_high_f32(x->r[2]), c3 = vget_high_f32(x->r[3]);
    const int fn = col.fn, amb = fn == 4 || fn == 8 || fn >= 9, high = fn >= 5, power = fn == 7 || fn >= 10, samb = fn == 6 || fn >= 9, stride = vp.stride, nofs = vp.nofs, tex = col.tex, fogmul = col.fogmul;
    const float *base = vp.p - vp.first * stride; float A1[4], A2[4], D[4], S[4]; F4 most = vdupq_n_f32(0); uint32x4_t any = vdupq_n_u32(0); const uint32x4_t alpha = vdupq_n_u32(col.a);
    const float us = tex ? col.t->us : 0, vs = tex ? col.t->vs : 0, uo = tex ? col.t->uo : 0, vo = tex ? col.t->vo : 0;
    for (int i = 0; i < 3; i++) {
        A1[i] = amb ? col.A[i] : 0; A2[i] = samb ? col.A[i] : 0; S[i] = col.S[i];
        D[i] = fn == 2 ? 128 * col.one : col.D[i];
    }
    for (; n > 0; n -= 4, idx += 4, uv += 8, o += 4, side += 4) {
        const float *p0 = base + idx[0] * stride, *p1 = base + idx[1] * stride, *p2 = base + idx[2] * stride, *p3 = base + idx[3] * stride;
        F4 X = vld1q_f32(p0), Y = vld1q_f32(p1), Z = vld1q_f32(p2), W = vld1q_f32(p3), vx, vy, vz, q, X1, Y1, sx, sy, f, r, g, b; uint32x4_t s;
        if (n > 8) { __builtin_prefetch(base + idx[8] * stride); __builtin_prefetch(base + idx[10] * stride); }
        __builtin_prefetch(o + 8, 1); __builtin_prefetch(o + 10, 1);
        turn(&X, &Y, &Z, &W);
        vx = vmlaq_lane_f32(vmlaq_lane_f32(vmlaq_lane_f32(vdupq_lane_f32(a3, 0), X, a0, 0), Y, a1, 0), Z, a2, 0);
        vy = vmlaq_lane_f32(vmlaq_lane_f32(vmlaq_lane_f32(vdupq_lane_f32(a3, 1), X, a0, 1), Y, a1, 1), Z, a2, 1);
        vz = vmlaq_lane_f32(vmlaq_lane_f32(vmlaq_lane_f32(vdupq_lane_f32(c3, 0), X, c0, 0), Y, c1, 0), Z, c2, 0);
        q = vminq_f32(recip(vz), vdupq_n_f32(3e38f));
        X1 = vmulq_n_f32(vx, vw.ax); Y1 = vmulq_n_f32(vy, vw.ay);
        s = vorrq_u32(bit(vcltq_f32(vz, vdupq_n_f32(vw.nz)), ONEAR), bit(vcgtq_f32(vz, vdupq_n_f32(vw.fz)), OFAR));
        s = vorrq_u32(s, vorrq_u32(bit(vcltq_f32(X1, vmulq_n_f32(vz, vw.x0)), OL), bit(vcgtq_f32(X1, vmulq_n_f32(vz, vw.x1)), OR)));
        s = vorrq_u32(s, vorrq_u32(bit(vcltq_f32(Y1, vmulq_n_f32(vz, vw.y0)), OT), bit(vcgtq_f32(Y1, vmulq_n_f32(vz, vw.y1)), OB)));
        sx = vmulq_f32(vaddq_f32(vdupq_n_f32(ox), vmulq_f32(X1, q)), vz); sy = vmulq_f32(vaddq_f32(vdupq_n_f32(oy), vmulq_f32(Y1, q)), vz);
        q = vminq_f32(vmaxq_f32(vmlaq_n_f32(vdupq_n_f32(-rd_za), q, -rd_zb), vdupq_n_f32(0)), vdupq_n_f32(65534.0f));
        q = vmulq_f32(vmlaq_n_f32(vdupq_n_f32(1), vcvtq_f32_s32(vcvtq_s32_f32(q)), -1.0f / 65535.0f), vz);
        f = vdupq_n_f32(255.0f);
        if (x->fog) f = vmaxq_f32(vdupq_n_f32(0), vminq_f32(f, vmulq_n_f32(vsubq_f32(vdupq_n_f32(x->fe), vz), x->fs)));
        { F4 e = vz, a = sx, c = sy, d = q; turn(&a, &c, &d, &e); vst1q_f32(&o[0].x, a); vst1q_f32(&o[1].x, c); vst1q_f32(&o[2].x, d); vst1q_f32(&o[3].x, e); }
        r = g = b = vdupq_n_f32(0);
        if (nofs && (mode != 2 || turned)) {
            F4 px = own ? X : vx, py = own ? Y : vy, pz = own ? Z : vz, nx, ny, nz;
            X = vld1q_f32(p0 + nofs); Y = vld1q_f32(p1 + nofs); Z = vld1q_f32(p2 + nofs); W = vld1q_f32(p3 + nofs);
            turn(&X, &Y, &Z, &W);
            nz = vmlaq_lane_f32(vmlaq_lane_f32(vmulq_lane_f32(X, c0, 0), Y, c1, 0), Z, c2, 0);
            s = vorrq_u32(s, bit(vcgtq_f32(nz, vdupq_n_f32(0)), AWAY));
            if (mode != 2 && fn > 2) {
                if (own) { nx = X; ny = Y; nz = Z; }
                else {
                    nx = vmlaq_lane_f32(vmlaq_lane_f32(vmulq_lane_f32(X, a0, 0), Y, a1, 0), Z, a2, 0);
                    ny = vmlaq_lane_f32(vmlaq_lane_f32(vmulq_lane_f32(X, a0, 1), Y, a1, 1), Z, a2, 1);
                }
                lights(x, nx, ny, nz, px, py, pz, &r, &g, &b);
            }
        }
        any = vorrq_u32(any, s); vst1q_u32(side, s);
        if (mode == 2) ;
        else if (fn <= 2) { r = vdupq_n_f32(D[0]); g = vdupq_n_f32(D[1]); b = vdupq_n_f32(D[2]); }
        else {
#define SHADE(v, i) { \
            F4 h = vaddq_f32(v, vdupq_n_f32(A2[i])), t = vmulq_n_f32(c01q(vaddq_f32(v, vdupq_n_f32(A1[i]))), D[i]); \
            if (high) t = vmlaq_n_f32(t, c01q(power ? p17q(h) : vsubq_f32(h, vdupq_n_f32(1))), S[i]); \
            v = t; }
            SHADE(r, 0) SHADE(g, 1) SHADE(b, 2)
#undef SHADE
        }
        if (mode != 2 && fogmul) { F4 m = vmulq_n_f32(f, 1.0f / 255); r = vmulq_f32(r, m); g = vmulq_f32(g, m); b = vmulq_f32(b, m); }
        if (mode != 2) most = vmaxq_f32(most, vmaxq_f32(r, vmaxq_f32(g, b)));
        {
            const F4 full = vdupq_n_f32(255); float32x4x2_t t = vld2q_f32(uv);
            uint32x4_t k;
            if (mode == 2) { k = vld1q_u32(cols); cols += 4; }
            else {
                k = vorrq_u32(vcvtq_u32_f32(vminq_f32(r, full)), alpha);
                k = vorrq_u32(k, vshlq_n_u32(vcvtq_u32_f32(vminq_f32(g, full)), 8)); k = vorrq_u32(k, vshlq_n_u32(vcvtq_u32_f32(vminq_f32(b, full)), 16));
                if (mode == 1) { vst1q_u32(cols, k); cols += 4; }
            }
            F4 u = vmlaq_n_f32(vdupq_n_f32(uo), t.val[0], us), v = vmlaq_n_f32(vdupq_n_f32(vo), t.val[1], vs), c = vreinterpretq_f32_u32(k);
            turn(&u, &v, &c, &f); vst1q_f32(&o[0].u, u); vst1q_f32(&o[1].u, v); vst1q_f32(&o[2].u, c); vst1q_f32(&o[3].u, f);
        }
    }
    *mostp = most;
    return any;
}
static unsigned fused4(RV *o, uint32_t *side, const uint16_t *idx, const float *uv, int n, float ox, float oy, int mode, uint32_t *cols, int turned)
{
    XF4 x; F4 most; uint32x4_t any;
    setup(&x);
    if (mode == 2) any = turned ? fuse4(o, side, idx, uv, n, ox, oy, &x, 1, &most, 2, cols, 1) : fuse4(o, side, idx, uv, n, ox, oy, &x, 1, &most, 2, cols, 0);
    else if (x.own) any = fuse4(o, side, idx, uv, n, ox, oy, &x, 1, &most, mode, cols, 1);
    else any = fuse4(o, side, idx, uv, n, ox, oy, &x, 0, &most, mode, cols, 1);
    float32x2_t h = vpmax_f32(vget_low_f32(most), vget_high_f32(most)); h = vpmax_f32(h, h); brightest = vget_lane_f32(h, 0);
    uint32x2_t w = vorr_u32(vget_low_u32(any), vget_high_u32(any));
    return vget_lane_u32(w, 0) | vget_lane_u32(w, 1);
}
