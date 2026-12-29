/* Converts strips to indexed meshes and caches them. Opaque meshes in front of the near plane are drawn in one call.
   Transparent, flat-shaded, near-clipped or overbright strips use the per-strip path in cnk.c. CVX_MESH=0 disables this. */
#include "../sys/host.h"
#include "vis.h"

/* A part: triangles that hang together by their vertices; nk triangles are drawn as they are, nb after them without their backs */
typedef struct { uint32_t name; uint16_t v, nv, t, nt; } Part;
typedef struct mesh { const CHUNK_HEAD *c; uint32_t sum; float uv; int nu, nt, born, off, bright, np, nk, nb, view; unsigned lo, hi; float *uvs; uint16_t *idx, *tri; uint32_t *cols; struct lkey *lk; Part *part; float *uvs0; uint16_t *idx0, *tri0, *seq; int nseq, flows, flat, step, still, seen, ahead; struct mesh *few; uint16_t *from; int tried; } Mesh;       /* seq: for sorted ones, each strip's length and corners */
#define MESHES 8192
typedef struct lkey { float l[8][8], D[3], S[3], A[3], spare; const float *p; unsigned sum[4], a; int nd, fn, n, set; } LKey;
enum { WORK, KEEP, KEPT };                              /* the colours: worked out, and kept, or those kept */
static Mesh mesh[MESHES]; static int meshes; static size_t mesh_bytes;

static inline CHUNK_HEAD *end_of(CHUNK_HEAD *c) { return (CHUNK_HEAD *)((unsigned short *)&c[1] + c->usSize); }

/* The game loads rooms over each other and moves some texture positions by writing them into the strips: so the strips are summed
   up each time and compared. That reads 6 bytes a corner. */
static uint32_t sum_of(const CHUNK_HEAD *c)
{
    const uint8_t *p = (const uint8_t *)c; int n = (4 + c->usSize * 2) >> 2; uint32_t a = 0x9E3779B9u, b = c->usSize, v;
    for (; n >= 2; n -= 2, p += 8) {
        __builtin_prefetch(p + 96);
        memcpy(&v, p, 4); a = (a ^ v) * 0x01000193u; memcpy(&v, p + 4, 4); b = (b ^ v) * 0x85EBCA6Bu;
        a ^= a >> 15;
    }
    if (n) { memcpy(&v, p, 4); a = (a ^ v) * 0x01000193u; }
    if (!(c->usSize & 1)) return a ^ b << 7 ^ b >> 9;
    unsigned short last; memcpy(&last, (const unsigned short *)&c[1] + c->usSize - 1, 2);
    return (a ^ last) * 0x01000193u ^ b << 7 ^ b >> 9;
}

static void mesh_drop(void) { for (int i = 0; i < MESHES; i++) { free(mesh[i].lk); free(mesh[i].few); } memset(mesh, 0, sizeof mesh); meshes = 0; mesh_bytes = 0; }

/* the room's meshes in parts, one after another in both lists */
static Part part[16384];
static int find(int *up, int i) { while (up[i] != i) i = up[i] = up[up[i]]; return i; }
static int parts(uint16_t *tri, int nt, uint16_t *idx, float (*uvs)[2], int nu, uint32_t sum)
{
    static int up[65536], no[65536]; static uint16_t t2[16384 * 3], i2[16388], to[16388]; static float u2[16388][2]; int i, a, n = 0, v = 0, t = 0;
    for (i = 0; i < nu; i++) { up[idx[i]] = idx[i]; no[idx[i]] = -1; }
    for (i = 0; i < nt; i++) { a = find(up, idx[tri[i * 3]]); up[find(up, idx[tri[i * 3 + 1]])] = a; up[find(up, idx[tri[i * 3 + 2]])] = a; }
    for (i = 0; i < nt; i++) { a = find(up, idx[tri[i * 3]]); if (no[a] < 0) { no[a] = n; part[n].name = (sum ^ i * 0x9E3779B1u) * 0x85EBCA6Bu & ~8u | (room_draw ? 4 : 12); part[n].nv = part[n].nt = 0; n++; } part[no[a]].nt++; }
    for (i = 0; i < nu; i++) { a = no[find(up, idx[i])]; if (a >= 0) part[a].nv++; }
    for (i = 0; i < n; i++) { part[i].v = v; v += part[i].nv; part[i].t = t; t += part[i].nt; part[i].nv = part[i].nt = 0; }
    for (i = 0; i < nu; i++) { a = no[find(up, idx[i])]; if (a < 0) continue; int k = part[a].v + part[a].nv++; to[i] = k; i2[k] = idx[i]; u2[k][0] = uvs[i][0]; u2[k][1] = uvs[i][1]; }
    for (i = 0; i < nt; i++) { a = no[find(up, idx[tri[i * 3]])]; int k = (part[a].t + part[a].nt++) * 3; for (int j = 0; j < 3; j++) t2[k + j] = to[tri[i * 3 + j]]; }
    memcpy(tri, t2, nt * 6); memcpy(idx, i2, nu * 2); memcpy(uvs, u2, nu * 8);
    return n;
}
/* for another view: the parts that are drawn put together, those without backs after the others */
static void arrange(Mesh *m, int view)
{
    int nu = 0, nt = 0; const Vis *v = view ? &vis[view - 1] : NULL; static uint8_t st[16384];
    m->view = view; m->nb = 0; m->lk->set = 0;
    for (int i = 0; i < m->np; i++) st[i] = v ? vis_state(v, m->part[i].name) : 0;
    for (int s = 0; s < 2; s++) {
        for (int i = 0; i < m->np; i++) if (st[i] == s) {
            const Part *p = &m->part[i]; const uint16_t *q = m->tri0 + p->t * 3; uint16_t *o = m->tri + nt * 3; int d = nu - p->v;
            memcpy(m->idx + nu, m->idx0 + p->v, p->nv * 2); memcpy(m->uvs + nu * 2, m->uvs0 + p->v * 2, p->nv * 8);
            for (int k = p->nt * 3; k > 0; k--) *o++ = *q++ + d;
            nu += p->nv; nt += p->nt;
        }
        if (!s) m->nk = nt;
    }
    m->nb = nt - m->nk; m->nu = nu; m->nt = nt;
    for (int i = nu; nu && i & 3; i++) { m->idx[i] = m->idx[nu - 1]; memcpy(m->uvs + i * 2, m->uvs + nu * 2 - 2, 8); }
}

/* the strips of c as a mesh; not if they are not what they should be */
static int mesh_make(Mesh *m, const CHUNK_HEAD *c, float uv)
{
    enum { MOST = 16384, SLOTS = 65536 };
    static int slot[SLOTS]; static uint16_t idx[MOST + 4], tri[MOST * 3]; static float uvs[MOST + 4][2];
    const unsigned short *p = (const unsigned short *)&c[1], *end = p + c->usSize; int next = *p >> 14 & 3, cnt = *p++ & 0x3FFF, nu = 0, nt = 0; unsigned lo = 65535, hi = 0;
    static uint16_t seq[MOST * 2]; int ns = 0; const int want = key.sorted;
    memset(slot, -1, sizeof slot);
    for (; cnt; cnt--) {
        if (p >= end) return 0;
        int n = (short)*p++, a = 0, b = 0, back = n < 0; if (back) n = -n;
        if (want) { if (ns + n + 1 > MOST * 2) return 0; seq[ns++] = n; }
             /* every other triangle of a strip runs the other way round */
        for (int i = 0; i < n; i++) {
            if (p >= end) return 0;
            unsigned v = *p++, h; int us = 0, vs = 0;
            if (uv != 0) { us = *p++; vs = *p++; } else if (i >= 2) p += next;
            float fu = us * uv, fv = vs * uv;
            for (h = (v * 0x9E3779B1u ^ us * 0x85EBCA77u ^ vs * 0xC2B2AE3Du) >> 7 & (SLOTS - 1); slot[h] >= 0; h = (h + 1) & (SLOTS - 1)) { int s = slot[h]; if (idx[s] == v && uvs[s][0] == fu && uvs[s][1] == fv) break; }
            if (slot[h] < 0) {
                if (nu >= MOST) return 0;
                slot[h] = nu; idx[nu] = v; uvs[nu][0] = fu; uvs[nu][1] = fv; nu++; if (v < lo) lo = v; if (v > hi) hi = v;
            }
            int s = slot[h]; if (want) seq[ns++] = s;
            if (i >= 2) { if (nt >= MOST) return 0; int f = (i & 1) ^ back; tri[nt * 3] = f ? b : a; tri[nt * 3 + 1] = f ? a : b; tri[nt * 3 + 2] = s; nt++; }
            a = b; b = s;
        }
    }
    if (p == end - 1 && !*p) p++;                       /* an empty chunk of two bytes, up to the next whole word */
    if (p != end) { static int said; if (said++ < 9) fprintf(stderr, "strips end %d after their size says\n", (int)(p - end)); return 0; }
    m->np = nt && !want && (nvis || vis_rec()) ? parts(tri, nt, idx, uvs, nu, m->sum) : 0; m->nk = nt; m->nb = m->view = 0;
    m->nu = nu; m->nt = nt; m->lo = lo; m->hi = hi;
    if (!nt) return 1;
    for (int i = nu; i & 3; i++) { idx[i] = idx[nu - 1]; memcpy(uvs[i], uvs[nu - 1], 8); }
    int k = (nu + 3) & ~3; size_t size = sizeof(LKey) + k * 8 + k * 4 + k * 2 + nt * 6, more = m->np ? m->np * sizeof(Part) + k * 8 + k * 2 + nt * 6 + 8 : want ? ns * 2 : 0; char *q = malloc(size + more);
    if (!q) return 0;
    m->lk = (LKey *)q; m->lk->set = 0; m->uvs = (float *)(m->lk + 1); m->cols = (uint32_t *)(m->uvs + k * 2); m->idx = (uint16_t *)(m->cols + k); m->tri = m->idx + k; mesh_bytes += size + more;
    memcpy(m->uvs, uvs, k * 8); memcpy(m->idx, idx, k * 2); memcpy(m->tri, tri, nt * 6);
    m->seq = NULL;
    if (want) { m->seq = (uint16_t *)(q + size); m->nseq = ns; memcpy(m->seq, seq, ns * 2); }
    if (m->np) {
        m->uvs0 = (float *)(((uintptr_t)(q + size) + 7) & ~(uintptr_t)7); m->part = (Part *)(m->uvs0 + k * 2); m->idx0 = (uint16_t *)(m->part + m->np); m->tri0 = m->idx0 + k;
        memcpy(m->uvs0, uvs, k * 8); memcpy(m->part, part, m->np * sizeof(Part)); memcpy(m->idx0, idx, k * 2); memcpy(m->tri0, tri, nt * 6);
    }
    return 1;
}

/* Water: the game writes new texture positions into the strips each tick, and nothing else. True, and the mesh has them, if c still is the
   mesh's strips and corners that were one still are. */
static int new_uvs(Mesh *m, const CHUNK_HEAD *c, float uv)
{
    static uint16_t us[16388][2]; static uint8_t got[16388]; int cnt, i;
    const uint16_t *p = (const uint16_t *)&c[1], *end = p + c->usSize, *q = m->seq, *qe = q + m->nseq;
    if (!q || uv == 0 || uv != m->uv) return 0;
    memset(got, 0, m->nu);
    for (cnt = *p++ & 0x3FFF; cnt; cnt--) {
        int n = (short)*p++; if (n < 0) n = -n;
        if (q >= qe || n != *q++ || p + n * 3 > end) return 0;
        for (; n > 0; n--, p += 3) {
            unsigned s = *q++; if (p[0] != m->idx[s]) return 0;
            if (!got[s]) { got[s] = 1; us[s][0] = p[1]; us[s][1] = p[2]; } else if (us[s][0] != p[1] || us[s][1] != p[2]) return 0;
        }
    }
    if (q != qe) return 0;
    for (i = 0; i < m->nu; i++) { m->uvs[i * 2] = us[i][0] * uv; m->uvs[i * 2 + 1] = us[i][1] * uv; }
    for (; i & 3; i++) { m->uvs[i * 2] = m->uvs[m->nu * 2 - 2]; m->uvs[i * 2 + 1] = m->uvs[m->nu * 2 - 1]; }
    return 1;
}

static Mesh *mesh_of(const CHUNK_HEAD *c, float uv)
{
    unsigned h = ((uintptr_t)c >> 2) * 2654435761u >> 19; uint32_t sum; Mesh *m;
    if (meshes > MESHES * 3 / 4 || mesh_bytes > 48u << 20) mesh_drop();
    while (mesh[h].c && mesh[h].c != c) h = (h + 1) & (MESHES - 1);
    m = &mesh[h];
    if (m->off > 0) { m->off--; return NULL; }
    /* At 60 fps the game's data is the same for a tick's two frames: what never changed while the first was drawn is not looked at
       again for the second. CVX_TWICE=1: looked at, and told if that was wrong. */
    if (!cvx_mid_mute && m->step == host_frame + 1 && m->still && m->c && m->uv == uv) {
        if (cvx_twice() && !m->flows && sum_of(c) != m->sum) fprintf(stderr, "TWICE: strips changed between a tick's frames, tick %d\n", host_frame);
        return m;
    }
    if (m->step != host_frame + 1) { m->step = cvx_mid_mute ? host_frame + 1 : 0; m->still = 1; }
    if (m->flows && new_uvs(m, c, uv)) { if (m->seen && m->seen == host_frame + 1) m->still = 0; m->seen = host_frame + 1; return m; }
    sum = sum_of(c);
    if (m->ahead && !key.sorted && m->sum == sum && m->uv == uv) m->ahead = 0;
    if (m->c && m->sum == sum && m->uv == uv && !m->ahead) return m;
    m->still = 0;
    if (m->ahead) { free(m->lk); free(m->few); m->few = NULL; m->tried = 0; m->sum = 0; m->lk = NULL; }
    if (m->c && m->sum != ~sum && m->lk && new_uvs(m, c, uv)) { m->sum = sum; m->flows = 1; return m; }
    if (!m->c) meshes++;
    else {
        int soon = host_frame - m->born < 20;           /* strips that keep changing are not worth it */
        free(m->lk); free(m->few); m->few = NULL; m->tried = 0;
        if (soon) { memset(m, 0, sizeof *m); m->c = c; m->off = 300; m->born = host_frame - 1000; return NULL; }
    }
    memset(m, 0, sizeof *m); m->c = c; m->sum = sum; m->uv = uv; m->born = host_frame;
    if (!mesh_make(m, c, uv)) { m->sum = ~sum; m->off = 1 << 30; return NULL; }
    return m;
}

/* A mesh keeps its last colours, and what they came from: nine of ten vertices of a still room are lit as in the frame before, and
   the frame between two ticks has the lights of the one after it. The lights are compared as the model sees them. What the camera's
   matrices leave in the last digits is let through (less than half a step of 255); it is always measured from the kept one. */
static int light_key(LKey *k)
{
    const float *M = vp.M; int i;
    if (vp.n < 8 || !vp.nofs || col.fogmul || (lit.n && !lit.rigid)) return 0;
    k->n = lit.n; k->nd = 0; k->fn = col.fn; k->a = col.a; k->p = vp.p; memcpy(k->sum, vp.sum, sizeof k->sum);
    memcpy(k->D, col.D, 12); memcpy(k->S, col.S, 12); memcpy(k->A, col.A, 12);
    if (k->fn <= 2) { k->n = 0; return 1; }
    for (i = 0; i < lit.n; i++) {
        const CNK_LIGHT *l = &lit.on[i]; float *o = k->l[i], cx = l->fCx, cy = l->fCy, cz = l->fCz, f = l->ulMode ? 1 : l->fI;
        if (l->ulMode) { cx -= M[12]; cy -= M[13]; cz -= M[14]; } else k->nd |= 1 << i;
        o[0] = M[0] * cx + M[1] * cy + M[2] * cz; o[1] = M[4] * cx + M[5] * cy + M[6] * cz; o[2] = M[8] * cx + M[9] * cy + M[10] * cz;
        o[3] = l->fR * f; o[4] = l->fG * f; o[5] = l->fB * f; o[6] = l->ulMode ? l->fNearRR : 1; o[7] = l->ulMode ? l->fFarRR : 1;
    }
    return 1;
}
static int light_same(const LKey *a, const LKey *b)
{
    if (!a->set || a->p != b->p || a->n != b->n || a->nd != b->nd || a->fn != b->fn || a->a != b->a || memcmp(a->sum, b->sum, sizeof a->sum) || memcmp(a->D, b->D, 36)) return 0;
    for (int i = 0; i < a->n; i++) {
        const float *p = a->l[i], *q = b->l[i]; float x = p[0] - q[0], y = p[1] - q[1], z = p[2] - q[2];
        if (p[6] != q[6] || p[7] != q[7] || x * x + y * y + z * z > 1e-6f * p[6]) return 0;
        if (fabsf(p[3] - q[3]) + fabsf(p[4] - q[4]) + fabsf(p[5] - q[5]) > 5e-4f) return 0;
    }
    return 1;
}

/* the mesh's vertices into the stream; returns the sides any is outside of */
static __attribute__((unused)) unsigned fused_c(RV *o, uint32_t *side, const Mesh *m, float ox, float oy, int mode)
{
    unsigned any = 0;
    for (int i = 0; i < m->nu; i++) {
        VU1_STRIP_BUF b; SV s = { &b, m->uvs[i * 2], m->uvs[i * 2 + 1] };
        OUT(&b) = 0; b.fIr = b.fIg = b.fIb = b.fA = b.fNz = 0;
        transform_c(&b, vp.p + (m->idx[i] - vp.first) * vp.stride, 1, vp.stride, vp.nofs);
        any |= side[i] = OUT(&b); put(o + i, &s, ox, oy);
        if (mode == KEEP) m->cols[i] = o[i].c; else if (mode == KEPT) o[i].c = m->cols[i];
    }
    return any;
}
#ifdef NEON
#define FUSED(o, side, m, ox, oy, k, t) fused4(o, side, m->idx, m->uvs, m->nu, ox, oy, k, m->cols, t)
#else
#define FUSED(o, side, m, ox, oy, k, t) fused_c(o, side, m, ox, oy, k)
#endif

/* draws a chunk of strips as a mesh; 0: not drawn, it has to go the other way */
/* a transparent mesh, its vertices in the stream from base on: strip by strip into the ordering table, each by the mean of its corners' depths */
static void sorted_strips(Mesh *m, int base, const uint32_t *side, unsigned skip, unsigned cut)
{
    static float z[16388]; const RV *v = rd_vb + base; const uint16_t *q = m->seq, *end = q + m->nseq; int i;
#ifdef __ARM_NEON__
    const float32x4_t B = vdupq_n_f32(-rd_zb), A = vdupq_n_f32(-rd_za), top = vdupq_n_f32(65534.0f);
    for (i = 0; i < m->nu; i += 4) {                        /* (z and the stream have room for three more) */
        float32x4_t w = vsetq_lane_f32(v[i].w, vdupq_n_f32(1), 0);
        if (i + 1 < m->nu) w = vsetq_lane_f32(v[i + 1].w, w, 1);
        if (i + 2 < m->nu) w = vsetq_lane_f32(v[i + 2].w, w, 2);
        if (i + 3 < m->nu) w = vsetq_lane_f32(v[i + 3].w, w, 3);
        float32x4_t r = vrecpeq_f32(w); r = vmulq_f32(r, vrecpsq_f32(w, r)); r = vmulq_f32(r, vrecpsq_f32(w, r));
        vst1q_f32(z + i, vminq_f32(vmaxq_f32(vmlaq_f32(A, B, r), vdupq_n_f32(0)), top));
    }
#else
    for (i = 0; i < m->nu; i++) { float d = -rd_zb * (1.0f / v[i].w) - rd_za; z[i] = !(d > 0) ? 0 : d > 65534.0f ? 65534.0f : d; }
#endif
    rd_nv += m->nu;
    /* water lies flat: nothing of it is in front of the rest of it, and what else is transparent stands on it or over it. So all of it at
       once, as far away as its furthest corner */
    static int whole = -1; if (whole < 0) whole = !(getenv("CVX_WATER") && getenv("CVX_WATER")[0] == '0');
    if (m->flows && whole && m->nt <= 4096) {
        if (!m->flat) {
            float lo[3], hi[3], size = 0, least = 1e30f;
            for (i = 0; i < m->nu; i++) { const float *p = vp.p + (m->idx[i] - vp.first) * vp.stride; for (int j = 0; j < 3; j++) { if (!i || p[j] < lo[j]) lo[j] = p[j]; if (!i || p[j] > hi[j]) hi[j] = p[j]; } }
            for (i = 0; i < 3; i++) { float d = hi[i] - lo[i]; if (d > size) size = d; if (d < least) least = d; }
            m->flat = least <= size * 0.002f ? 1 : -1;
        }
        if (m->flat > 0) {
            /* in slices by distance: a big pane over or under the water is sorted by its middle, and the water keeps its side of it */
            static int slices = 0; if (!slices) slices = getenv("CVX_SLICES") ? atoi(getenv("CVX_SLICES")) : 16;
            static struct { int n, nt; const uint16_t *q[4096]; } g[16]; static float mean[4096]; float far = 1e30f, near = 0; int k = 0, a;
            for (const uint16_t *p = q; p < end && k < 4096; p += *p + 1, k++) { float sum = 0; for (i = 1; i <= p[0]; i++) sum += z[p[i]]; mean[k] = p[0] ? sum / p[0] : 0; if (mean[k] < far) far = mean[k]; if (mean[k] > near) near = mean[k]; }
            if (slices > 16) slices = 16;
            for (a = 0; a < slices; a++) g[a].n = g[a].nt = 0;
            k = 0; float by = slices / (cvx_bin(near) - cvx_bin(far) + 1.0f); int b0 = cvx_bin(far);
            for (const uint16_t *p = q; p < end && k < 4096; p += *p + 1, k++) {
                if (p[0] < 3) continue;
                if (cut) { unsigned all = skip; for (i = 1; i <= p[0]; i++) all &= side[p[i]]; if (all) continue; }
                a = (cvx_bin(mean[k]) - b0) * by; if (a < 0) a = 0; if (a >= slices) a = slices - 1;
                g[a].q[g[a].n++] = p; g[a].nt += p[0] - 2;
            }
            /* each slice with its own vertices next to each other: a draw costs the driver all between its lowest and its highest */
            static uint16_t to[16388], of[16388]; memset(of, 0, m->nu * sizeof *of);
            for (a = 0; a < slices; a++) if (g[a].n) {
                if (rd_nv + g[a].nt + 2 * g[a].n > RD_VMAX) break;
                uint32_t *o = rd_sorted(key.k, g[a].nt * 3, b0 + (int)((a + 0.5f) / by)); int nv = rd_nv;
                for (k = 0; k < g[a].n; k++) {
                    const uint16_t *p = g[a].q[k]; uint32_t x = 0, y = 0;
                    if (k + 1 < g[a].n) __builtin_prefetch(g[a].q[k + 1]);
                    for (i = 1; i <= p[0]; i++) {
                        unsigned c = p[i]; if (of[c] != a + 1) { of[c] = a + 1; to[c] = nv - rd_nv; rd_vb[nv++] = rd_vb[base + c]; }
                        uint32_t w = rd_nv + to[c];
                        if (i >= 3) { o[0] = x; o[1] = y; o[2] = w; o += 3; }
                        x = y; y = w;
                    }
                }
                rd_nv = nv;
            }
            return;
        }
    }
    for (int n; q < end; q += n) {
        n = *q++; if (n < 3) continue;
        float sum = 0; for (i = 0; i < n; i++) sum += z[q[i]];
        if (cut) { unsigned all = skip; for (i = 0; i < n; i++) all &= side[q[i]]; if (all) continue; }
        uint32_t *o = rd_sorted(key.k, (n - 2) * 3, cvx_bin(sum / n)); int made = 0;
        for (i = 2; i < n; i++) {
            if (cut && (side[q[i - 2]] & side[q[i - 1]] & side[q[i]] & skip)) continue;
            o[0] = base + q[i - 2]; o[1] = base + q[i - 1]; o[2] = base + q[i]; o += 3; made++;
        }
        if (made < n - 2) rd_trim((n - 2 - made) * 3);
    }
}

/* A room is ready, its first frame is still dark: its opaque strips are worked out now, all of them, and not when a camera first shows them.
   One that turns out to be drawn as transparent is made again then. CVX_READY=0: not. */
void cvx_ready(void)
{
    const char *e = getenv("CVX_READY"); int i, was = room_draw, sorted = key.sorted; uint64_t t = host_us(); int n = 0;
    if ((e && *e == '0') || !rom->mdl.objP) return;
    room_draw = 1; key.sorted = 0;
    for (i = 0; i < (int)rom->mdl.obj_num; i++) {
        const NJS_CNK_MODEL *o = rom->mdl.objP[i].model; if (!o || !o->plist) continue;
        for (const uint8_t *q = (const uint8_t *)o->plist; *q != 0xFF;) {
            const CHUNK_HEAD *c = (const CHUNK_HEAD *)q; int k = c->ucType;
            if (k < 1) { q += 2; continue; }
            if (k < 16) { q += 4; continue; }
            if (k >= 64 && k <= 66 && !(c->ucHeadBits & 0x28) && meshes < MESHES / 2 && mesh_bytes < 32u << 20) {
                int had = meshes; Mesh *m = mesh_of(c, k == 64 ? 0 : k == 65 ? 0.003921569f : 0.0009775171f);
                if (m && meshes > had) { m->ahead = 1; m->born = host_frame - 1000; m->step = 0; n++; }
            }
            q += 4 + c->usSize * 2;
        }
    }
    room_draw = was; key.sorted = sorted;
    if (getenv("CVX_LOG")) fprintf(stderr, "ready: %d of the room's strips in %d us\n", n, (int)(host_us() - t));
}

/* Water (0140) is tiles of five by five squares in one plane, every corner of them with its texture position: 2,464 corners. A tile that is a
   whole rectangle, its texture spread evenly, is the same image with four. So a second, small mesh, for as long as the sheet lies still;
   with a wave in it, or a lamp near it, the game's own. The texture positions are the game's of this tick. CVX_TILES=0: not. */
static Mesh *tiles(Mesh *m)
{
    static int on = -1; if (on < 0) on = !(getenv("CVX_TILES") && getenv("CVX_TILES")[0] == '0');
    int i, j, k, nu = 0, ns = 0, nt = 0; const uint16_t *q, *end = m->seq + m->nseq;
    if (!on || !vp.level || m->nu < 64) return NULL;
    if (vp.nofs && col.fn > 2) for (i = 0; i < lit.n; i++) if (lit.on[i].ulMode) return NULL;
    if (m->tried && !m->few) return NULL;
    if (!m->few) {
        static int up[16388]; static uint16_t to[16388], from[16388], seq[32768]; static uint8_t whole[16388];
        static struct { float lo[2], hi[2], area; int c[4], n; } b[16388];
#define AT(a) (vp.p + (m->idx[a] - vp.first) * vp.stride)
        m->tried = 1;
        for (i = 0; i < m->nu; i++) { up[i] = i; b[i].area = 0; b[i].n = 0; whole[i] = 1; to[i] = 0xFFFF; }
        for (q = m->seq; q < end; q += *q + 1) for (i = 2; i <= *q; i++) up[find(up, q[i])] = find(up, q[1]);
        for (i = 0; i < m->nu; i++) {
            const float *p = AT(i); k = find(up, i); if (!b[k].n++) { b[k].lo[0] = b[k].hi[0] = p[0]; b[k].lo[1] = b[k].hi[1] = p[2]; }
            for (j = 0; j < 2; j++) { if (p[j * 2] < b[k].lo[j]) b[k].lo[j] = p[j * 2]; if (p[j * 2] > b[k].hi[j]) b[k].hi[j] = p[j * 2]; }
        }
        for (q = m->seq; q < end; q += *q + 1) for (i = 3; i <= *q; i++) { const float *x = AT(q[i - 2]), *y = AT(q[i - 1]), *z = AT(q[i]); b[find(up, q[1])].area += fabsf((y[0] - x[0]) * (z[2] - x[2]) - (z[0] - x[0]) * (y[2] - x[2])) * 0.5f; }
        for (k = 0; k < m->nu; k++) if (up[k] == k) {
            float w = b[k].hi[0] - b[k].lo[0], h = b[k].hi[1] - b[k].lo[1];
            if (b[k].n < 5 || !(w > 0) || !(h > 0) || fabsf(b[k].area - w * h) > 1e-3f * w * h) whole[k] = 0;
            for (j = 0; j < 4; j++) b[k].c[j] = -1;
        }
        for (i = 0; i < m->nu; i++) { const float *p = AT(i); k = find(up, i); if (whole[k]) for (j = 0; j < 4; j++) if (p[0] == (j & 1 ? b[k].hi : b[k].lo)[0] && p[2] == (j & 2 ? b[k].hi : b[k].lo)[1]) b[k].c[j] = i; }
        for (k = 0; k < m->nu; k++) if (up[k] == k && whole[k]) for (j = 0; j < 4; j++) if (b[k].c[j] < 0) whole[k] = 0;
        for (i = 0; i < m->nu; i++) if (whole[k = find(up, i)]) {
            const float *p = AT(i); const int *c = b[k].c; float s = (p[0] - b[k].lo[0]) / (b[k].hi[0] - b[k].lo[0]), t = (p[2] - b[k].lo[1]) / (b[k].hi[1] - b[k].lo[1]);
            for (j = 0; j < 2; j++) { const float *u = m->uvs + j; float e = (u[c[0] * 2] * (1 - s) + u[c[1] * 2] * s) * (1 - t) + (u[c[2] * 2] * (1 - s) + u[c[3] * 2] * s) * t; if (fabsf(e - u[i * 2]) > 0.005f) { whole[k] = 0; break; } }
        }
#undef AT
#define USE(a) (to[a] != 0xFFFF ? to[a] : (from[nu] = (a), to[a] = nu++))
        for (k = 0; k < m->nu; k++) if (up[k] == k && whole[k]) { seq[ns++] = 4; for (j = 0; j < 4; j++) { i = b[k].c[j]; int x = USE(i); seq[ns++] = x; } nt += 2; }
        for (q = m->seq; q < end; q += *q + 1) if (*q >= 3 && !whole[find(up, q[1])]) { seq[ns++] = *q; for (i = 1; i <= *q; i++) { int x = USE(q[i]); seq[ns++] = x; } nt += *q - 2; }
#undef USE
        if (nu > m->nu / 2) return NULL;
        k = (nu + 3) & ~3; Mesh *f = malloc(sizeof *f + sizeof(LKey) + k * 8 + k * 4 + k * 2 + k * 2 + ns * 2 + 16); if (!f) return NULL;
        *f = *m; f->few = NULL; f->np = f->bright = f->nb = 0; f->nu = nu; f->nt = f->nk = nt; f->nseq = ns; f->flat = 1;
        f->lk = (LKey *)(((uintptr_t)(f + 1) + 7) & ~(uintptr_t)7); f->lk->set = 0; f->uvs = (float *)(f->lk + 1); f->cols = (uint32_t *)(f->uvs + k * 2); f->idx = (uint16_t *)(f->cols + k); f->from = f->idx + k; f->seq = f->from + k;
        for (i = 0; i < k; i++) { f->from[i] = from[i < nu ? i : nu - 1]; f->idx[i] = m->idx[f->from[i]]; }
        memcpy(f->seq, seq, ns * 2); m->few = f;
        if (getenv("CVX_LOG")) fprintf(stderr, "a sheet of %d corners as %d\n", m->nu, nu);
    }
    Mesh *f = m->few;
    for (i = (f->nu + 3) & ~3; i-- > 0;) memcpy(f->uvs + i * 2, m->uvs + f->from[i] * 2, 8);
    return f;
}

static int fused(const CHUNK_HEAD *c, float uv, int how)
{
    static int on = -1, keep = -1; static uint32_t side[16388]; static LKey now; const unsigned skip = how & SINGLE ? 127 : 63;
    if (on < 0) on = !(getenv("CVX_MESH") && getenv("CVX_MESH")[0] == '0');
    if (!on || vp.near) return 0;
    Mesh *m = mesh_of(c, uv); unsigned any; int i, made = 0; uint32_t *o; const uint16_t *t;
    if (!m || (key.sorted && !m->seq)) return 0;
    if (m->np && !vis_rec() && m->view != (room_draw ? vis_id : vis_other)) arrange(m, room_draw ? vis_id : vis_other);
    if (!m->nt) return 1;
    if (m->bright > 0) { m->bright--; return 0; }
    if ((int)m->lo < vp.first || (int)m->hi >= vp.first + vp.n) { static int said; if (said++ < 9) fprintf(stderr, "strips of vertices %u to %u, the model's are %d to %d\n", m->lo, m->hi, vp.first, vp.first + vp.n - 1); return 0; }
    if (m->flows && m->flat > 0 && key.sorted) { Mesh *f = tiles(m); if (f) m = f; }
    rd_rewind();
    if (rd_nv + m->nu + 4 > RD_VMAX) return 0;
    colour_one(col.tex ? RD_ONE : 1); brightest = 0; xM = vp.M;
    if (keep < 0) keep = !(getenv("CVX_KEEP") && getenv("CVX_KEEP")[0] == '0');
    int base = rd_nv, mode = WORK;
    if (keep && light_key(&now)) mode = light_same(m->lk, &now) ? KEPT : KEEP;
    any = FUSED(rd_vb + base, side, m, fVu1OffsetX - 1728.0f, fVu1OffsetY - 1808.0f, mode, how & SINGLE);
    if (mode == KEPT) brightest = 0;                    /* kept colours were not too bright */
    else if (mode == KEEP && (brightest < 256 || !col.tex)) { *m->lk = now; m->lk->set = 1; }
    else if (mode == KEEP) m->lk->set = 0;
    if (any & ONEAR) return 0;
    if (col.tex && (brightest >= 256 || RD_ONE <= 1)) { m->bright = 30; return 0; }
    if (key.sorted) { sorted_strips(m, base, side, skip, any & skip); return 1; }
    if (vis_rec() && (!room_draw || vis_key)) for (int id = room_draw ? vis_id : vis_other, i = 0; i < m->np; i++) vis_tag(base + m->part[i].v, m->part[i].nv, room_draw ? vis_key : vis_other_key, m->part[i].name, id ? vis_state(&vis[id - 1], m->part[i].name) : 0);
    rd_nv += m->nu; o = rd_opaque(key.k, m->nt * 3); t = m->tri;
    const int all = !(any & skip);
    if (m->nb) {
        const RV *v = rd_vb + base; const uint16_t *q = t + m->nk * 3; uint32_t *w = o + (all ? m->nk * 3 : 0);
        if (!all) for (i = m->nk; i > 0; i--, t += 3) { unsigned x = t[0], y = t[1], z = t[2]; w[0] = base + x; w[1] = base + y; w[2] = base + z; w += !(side[x] & side[y] & side[z] & skip) * 3; }
        for (i = m->nb; i > 0; i--, q += 3) { unsigned x = q[0], y = q[1], z = q[2]; if ((side[x] & side[y] & side[z] & skip) || is_back(v + x, v + y, v + z)) continue; w[0] = base + x; w[1] = base + y; w[2] = base + z; w += 3; }
        if (w - o < m->nt * 3) rd_trim(m->nt * 3 - (int)(w - o));
        if (!all) return 1;
    }
    if (all) {
#ifdef NEON
        const uint32x4_t b = vdupq_n_u32(base); int n = m->nk * 3;
        for (; n >= 8; n -= 8, t += 8, o += 8) { uint16x8_t v = vld1q_u16(t); __builtin_prefetch(t + 48); vst1q_u32(o, vaddw_u16(b, vget_low_u16(v))); vst1q_u32(o + 4, vaddw_u16(b, vget_high_u16(v))); }
        while (n-- > 0) *o++ = base + *t++;
#else
        for (i = m->nk * 3; i > 0; i--) *o++ = base + *t++;
#endif
        return 1;
    }
    for (i = m->nt; i > 0; i--, t += 3) {
        unsigned x = t[0], y = t[1], z = t[2];
        o[0] = base + x; o[1] = base + y; o[2] = base + z;          /* written always, kept if in sight: no branch to guess wrong */
        int keep = !(side[x] & side[y] & side[z] & skip); o += keep * 3; made += keep;
    }
    if (made < m->nt) rd_trim((m->nt - made) * 3);
    return 1;
}
