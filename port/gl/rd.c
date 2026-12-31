/* OpenGL 1.4 fixed-function renderer: batching, ordering table, textures, screen captures, shadow volumes. */
#include "rd.h"
#include <SDL.h>
#include <SDL_opengl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef CVX_PINEDRA
#include <pinedra.h>
#endif

#define W 640
#define H 480
#define BINS 4096

RV *rd_vb; int rd_nv;
float rd_za, rd_zb;
int rd_fog_black = 1, rd_fog_on;
RDTex rd_tex[RD_SLOTS];
struct rd_stats rd_stat;

static uint32_t *ib; static int ni, run0;               /* indices drawn in order, and where the open run starts */
static RDKey cur; static int cur_ok;
#define IMAX (512 * 1024)
#define SMAX (384 * 1024)
#define EMAX 65536
static uint32_t *sb; static int ns;                     /* indices of the ordering table's entries */
static struct ent { RDKey k; int first, n, next; } *ents; static int ne;
static int head[BINS], tail[BINS], lastkind;
static float fogc[4], back[4];
static int sc[4] = { 0, 0, W, H };
static int volume;

static PFNGLBLENDEQUATIONPROC pBlendEquation;
static PFNGLBLENDCOLORPROC pBlendColor;
#ifndef CVX_PINEDRA
static PFNGLFOGCOORDPOINTERPROC pFogCoordPointer;
#endif

static RDKey gk; static int gk_ok;                      /* what the driver has now */

void rd_init(void)
{
    rd_vb = malloc(RD_VMAX * sizeof *rd_vb); ib = malloc(IMAX * 4); sb = malloc(SMAX * 4); ents = malloc(EMAX * sizeof *ents);
    if (!rd_vb || !ib || !sb || !ents) { fprintf(stderr, "renderer: out of memory\n"); exit(1); }
    memset(rd_vb, 0, RD_VMAX * sizeof *rd_vb); memset(ib, 0, IMAX * 4); memset(sb, 0, SMAX * 4); /* touched now, not in play */
    pBlendEquation = (PFNGLBLENDEQUATIONPROC)SDL_GL_GetProcAddress("glBlendEquation");
    pBlendColor = (PFNGLBLENDCOLORPROC)SDL_GL_GetProcAddress("glBlendColor");
    glViewport(0, 0, W, H);
    glDisable(GL_DITHER); glDisable(GL_CULL_FACE); glDisable(GL_LIGHTING);
    glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL); glClearDepth(1.0);
    glAlphaFunc(GL_GREATER, 0.0f); glEnable(GL_ALPHA_TEST);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    /* the console's colours modulate with 128 as one */
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
    glTexEnvi(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_MODULATE); glTexEnvi(GL_TEXTURE_ENV, GL_COMBINE_ALPHA, GL_MODULATE);
    glTexEnvi(GL_TEXTURE_ENV, GL_SOURCE0_RGB, GL_TEXTURE); glTexEnvi(GL_TEXTURE_ENV, GL_SOURCE1_RGB, GL_PRIMARY_COLOR);
    glTexEnvi(GL_TEXTURE_ENV, GL_SOURCE0_ALPHA, GL_TEXTURE); glTexEnvi(GL_TEXTURE_ENV, GL_SOURCE1_ALPHA, GL_PRIMARY_COLOR);
    glTexEnvi(GL_TEXTURE_ENV, GL_OPERAND0_RGB, GL_SRC_COLOR); glTexEnvi(GL_TEXTURE_ENV, GL_OPERAND1_RGB, GL_SRC_COLOR);
    glTexEnvi(GL_TEXTURE_ENV, GL_OPERAND0_ALPHA, GL_SRC_ALPHA); glTexEnvi(GL_TEXTURE_ENV, GL_OPERAND1_ALPHA, GL_SRC_ALPHA);
    glTexEnvf(GL_TEXTURE_ENV, GL_RGB_SCALE, 1.0f);
    glFogi(GL_FOG_MODE, GL_LINEAR); glHint(GL_FOG_HINT, GL_FASTEST);
    glEnableClientState(GL_VERTEX_ARRAY); glEnableClientState(GL_COLOR_ARRAY); glEnableClientState(GL_TEXTURE_COORD_ARRAY);
    glVertexPointer(4, GL_FLOAT, sizeof(RV), &rd_vb->x);
    glColorPointer(4, GL_UNSIGNED_BYTE, sizeof(RV), &rd_vb->c);
    glTexCoordPointer(2, GL_FLOAT, sizeof(RV), &rd_vb->u);
#ifdef CVX_PINEDRA
    /* Pinedra's window vertices would take ours as they are, but with fog it works on each in binary64 and sends every triangle as
       three; its path for ordinary draws takes a shared vertex once. So x, y and z go in times w, and these two matrices
       make of them what was on the screen, with the distance as the eye's z, where the fog comes from. */
    {
        static const float mv[16] = { 1, 0, 0, 0,  0, 1, 0, 0,  0, 0, 0, 1,  0, 0, -1, 0 };                /* eye: x, y, -w, z */
        static const float pr[16] = { 2.0f / W, 0, 0, 0,  0, -2.0f / H, 0, 0,  1, -1, 1, -1,  0, 0, 2, 0 };
        glMatrixMode(GL_PROJECTION); glLoadMatrixf(pr); glMatrixMode(GL_MODELVIEW); glLoadMatrixf(mv);
    }
#else
    pFogCoordPointer = (PFNGLFOGCOORDPOINTERPROC)SDL_GL_GetProcAddress("glFogCoordPointer");
    glMatrixMode(GL_PROJECTION); glLoadIdentity(); glOrtho(0, W, H, 0, 0, -1);
    glMatrixMode(GL_MODELVIEW); glLoadIdentity();
    pFogCoordPointer(GL_FLOAT, sizeof(RV), &rd_vb->f); glEnableClientState(GL_FOG_COORDINATE_ARRAY);
    glFogi(GL_FOG_COORDINATE_SOURCE, GL_FOG_COORDINATE);
    glFogf(GL_FOG_START, 255.0f); glFogf(GL_FOG_END, 0.0f);     /* the console's factor: 255 is clear, 0 all fog */
#endif
    rd_clear_sorted();
}

static void set(GLenum cap, int on) { if (on) glEnable(cap); else glDisable(cap); }

static int sharp;
void rd_sharp(int on) { if (on != sharp) { rd_flush(); sharp = on; gk_ok = 0; } }   /* textures without smoothing */
/* Wrap and filters belong to the texture object: what each has. Told to the driver before the image: a texture that begins to want
   mipmaps after it went up is read back from the core's memory and made again, 27 ms in the middle of play. */
static uint8_t have[RD_SLOTS];
static void params(int slot, int clamp)
{
    if (rd_tex[slot].capture && rd_tex[slot].h == H) clamp = 3;  /* the core copies into a size like that only when it is clamped */
    uint8_t mips = rd_tex[slot].mips, want = 4 | clamp | sharp << 3 | mips << 4;
    if (have[slot] == want) return;
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, clamp & 1 ? GL_CLAMP_TO_EDGE : GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, clamp & 2 ? GL_CLAMP_TO_EDGE : GL_REPEAT);
    if (!have[slot] || (have[slot] ^ want) & 24) {
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, mips ? (sharp ? GL_NEAREST_MIPMAP_NEAREST : GL_LINEAR_MIPMAP_NEAREST) : sharp ? GL_NEAREST : GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, sharp ? GL_NEAREST : GL_LINEAR);
    }
    have[slot] = want;
}

static void apply(RDKey k)
{
    unsigned d = gk_ok ? k.s.flags ^ gk.s.flags : 255;
    if (gk_ok && k.k == gk.k) return;
    rd_stat.states++;
    if (d & RD_TEX) set(GL_TEXTURE_2D, k.s.flags & RD_TEX);
    if (d & RD_BLEND) set(GL_BLEND, k.s.flags & RD_BLEND);
    if (d & RD_NOZW) glDepthMask(!(k.s.flags & RD_NOZW));
    if (d & RD_FOG) set(GL_FOG, k.s.flags & RD_FOG);
    if (d & RD_BRIGHT) glTexEnvf(GL_TEXTURE_ENV, GL_RGB_SCALE, k.s.flags & RD_BRIGHT ? 2.0f : 1.0f);
    if ((k.s.flags & RD_BLEND) && (!gk_ok || k.s.blend != gk.s.blend || (d & RD_BLEND))) {
        GLenum eq = k.s.blend == BL_SUBEIGHTH ? GL_FUNC_SUBTRACT : k.s.blend == BL_SUB ? GL_FUNC_REVERSE_SUBTRACT : GL_FUNC_ADD;
        static GLenum now = GL_FUNC_ADD;
        if (eq != now && pBlendEquation) { pBlendEquation(eq); now = eq; }
        switch (k.s.blend) {
        case BL_NONE: glBlendFunc(GL_ONE, GL_ZERO); break;
        case BL_ALPHA: glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA); break;
        case BL_ADD: glBlendFunc(GL_SRC_ALPHA, GL_ONE); break;
        case BL_DARK: glBlendFunc(GL_ZERO, GL_ONE_MINUS_SRC_ALPHA); break;
        case BL_ONEONE: case BL_SUB: glBlendFunc(GL_ONE, GL_ONE); break;
        case BL_SUBEIGHTH: if (pBlendColor) pBlendColor(0.125f, 0.125f, 0.125f, 0.125f); glBlendFunc(GL_ONE, GL_CONSTANT_COLOR); break;
        case BL_INVALPHA: glBlendFunc(GL_ONE_MINUS_SRC_ALPHA, GL_SRC_ALPHA); break;
        }
    }
    if (k.s.flags & RD_TEX) {
        if (!gk_ok || (d & RD_TEX) || k.s.tex != gk.s.tex) {
            glBindTexture(GL_TEXTURE_2D, rd_tex[k.s.tex].gl);
            if (k.s.clamp == gk.s.clamp && gk_ok) goto wrap;
        }
        if (!gk_ok || k.s.clamp != gk.s.clamp || (d & RD_TEX)) {
wrap:       params(k.s.tex, k.s.clamp);
        }
    }
    gk = k; gk_ok = 1;
}

#ifdef CVX_RECORD
#include "../tools/vis/record.h"
#endif
static int nodraw = -1;
enum { BAR = 48 };
static int bars; static void sciss(void);
static void draw(RDKey k, const uint32_t *i, int n)
{
    if (bars && n && (rd_vb[i[0]].w == 1 || rd_vb[i[n - 1]].w == 1)) { bars = 0; sciss(); }
    if (nodraw < 0) nodraw = getenv("CVX_NODRAW") != NULL;
    if (!n || nodraw) return;
#ifdef CVX_RECORD
    if (vis_rec()) vis_draw(k, i, n);
#endif
    apply(k);
    glDrawElements(k.s.flags & RD_LINE ? GL_LINES : GL_TRIANGLES, n, GL_UNSIGNED_INT, i);
    rd_stat.draws++; rd_stat.tris += n / 3;
}

static void close_run(void) { if (ni > run0) { draw(cur, ib + run0, ni - run0); run0 = ni; } }

void rd_flush(void)
{
    close_run();
}

/* A draw's vertices are copied when it is given (by GL's rule for arrays), so their place is free again. Going round in 64 KB
   keeps them in the cache; a whole frame's 700 KB is more than all of it. What waits for the ordering table stays. */
static int floor_nv, kept, spent;
void rd_rewind(void)
{
    if (kept) { floor_nv = rd_nv; kept = 0; return; }
    if (rd_nv - floor_nv < 2048) return;
    rd_flush(); spent += rd_nv - floor_nv; rd_nv = floor_nv; ni = run0 = 0;
}

uint32_t *rd_opaque(RDKey k, int n)
{
    if (!cur_ok || k.k != cur.k || ni + n > IMAX) {
        rd_flush();
        if (ni + n > IMAX) ni = run0 = 0;
        cur = k; cur_ok = 1;
    }
    ni += n; lastkind = 0;
    return ib + ni - n;
}

uint32_t *rd_sorted(RDKey k, int n, int bin)
{
    if (ns + n > SMAX || ne >= EMAX) { static uint32_t dump[4096 * 3]; lastkind = 2; return dump; }
    kept = 1;
    if (bin < 0) bin = 0; else if (bin >= BINS) bin = BINS - 1;
    struct ent *e = &ents[ne];
    e->k = k; e->first = ns; e->n = n; e->next = -1;
    if (head[bin] < 0) head[bin] = ne; else ents[tail[bin]].next = ne;
    tail[bin] = ne++; ns += n; lastkind = 1; rd_stat.sorted++;
    return sb + ns - n;
}

void rd_trim(int n)
{
    if (lastkind == 0) ni -= n;
    else if (lastkind == 1) { ns -= n; ents[ne - 1].n -= n; }
}

void rd_clear_sorted(void) { memset(head, -1, sizeof head); ne = ns = 0; }

/* A sorted piece's vertices again, in drawing order: a draw whose indices jump about the frame costs the driver every vertex
   between the lowest and the highest. */
static void place(const uint32_t *i, int n)
{
    uint32_t lo = i[0], hi = i[0];
    for (int j = 1; j < n; j++) { if (i[j] < lo) lo = i[j]; if (i[j] > hi) hi = i[j]; }
    if (rd_nv + n > RD_VMAX) { memcpy(ib + ni, i, n * 4); ni += n; return; }
    if (hi - lo < (uint32_t)n) {
        memcpy(rd_vb + rd_nv, rd_vb + lo, (hi - lo + 1) * sizeof(RV));
        for (int j = 0; j < n; j++) ib[ni++] = i[j] - lo + rd_nv;
        rd_nv += hi - lo + 1;
    } else for (int j = 0; j < n; j++) { rd_vb[rd_nv] = rd_vb[i[j]]; ib[ni++] = rd_nv++; }
}

void rd_draw_sorted(void)
{
    rd_flush();
    if (!ne) return;
    /* A run: what follows in the order with the same state. Its vertices are drawn from where they are when they lie close together (the
       strips of one model, only in another order), else put together again. */
    static int run[EMAX]; int nr = 0, nv0 = rd_nv;
    for (int b = 0; b <= BINS; b++)
        for (int e = b < BINS ? head[b] : -2; e != -1; e = e < 0 ? -1 : ents[e].next) {
            if (e >= 0 && !ents[e].n) continue;
            if (nr && (e < 0 || ents[e].k.k != ents[run[0]].k.k)) {
                uint32_t lo = ~0u, hi = 0; int copied = 0, total = 0, start;
                for (int r = 0; r < nr; r++) {
                    const uint32_t *q = sb + ents[run[r]].first; int n = ents[run[r]].n; uint32_t l = q[0], h = q[0];
                    for (int i = 1; i < n; i++) { if (q[i] < l) l = q[i]; if (q[i] > h) h = q[i]; }
                    copied += h - l < (uint32_t)n ? (int)(h - l + 1) : n; total += n; if (l < lo) lo = l; if (h > hi) hi = h;
                }
                int stay = hi - lo < (uint32_t)copied;
                if (ni + (stay ? total : 0) > IMAX) ni = 0;
                start = ni;
                for (int r = 0; r < nr; r++) {
                    const struct ent *p = &ents[run[r]];
                    if (stay) { memcpy(ib + ni, sb + p->first, p->n * 4); ni += p->n; continue; }
                    if (ni + p->n > IMAX) { draw(ents[run[0]].k, ib + start, ni - start); ni = start = 0; }
                    place(sb + p->first, p->n);
                }
                draw(ents[run[0]].k, ib + start, ni - start); nr = 0;
                if (rd_nv - nv0 >= 2048) { spent += rd_nv - nv0; rd_nv = nv0; ni = 0; }
            }
            if (e >= 0) run[nr++] = e;
        }
    run0 = ni; cur_ok = 0;
}

static void sciss(void)
{
    int y0 = sc[1], y1 = sc[3];
    if (bars) { if (y0 < BAR) y0 = BAR; if (y1 > H - BAR) y1 = H - BAR; if (y1 < y0) y1 = y0; }
    if (sc[0] <= 0 && y0 <= 0 && sc[2] >= W && y1 >= H) { glDisable(GL_SCISSOR_TEST); return; }
    glEnable(GL_SCISSOR_TEST); glScissor(sc[0], H - y1, sc[2] - sc[0], y1 - y0);
}
/* A scene's black bars are drawn over the finished frame; while they are closed nothing of the room is drawn below them. It ends with
   the first draw of something flat (distance 1): the bars themselves, text. */
void rd_bars(int on) { if (on != bars) { rd_flush(); bars = on; sciss(); } }
void rd_scissor(int x0, int y0, int x1, int y1)
{
    if (x0 < 0) x0 = 0; if (y0 < 0) y0 = 0; if (x1 > W) x1 = W; if (y1 > H) y1 = H;
    if (x1 < x0) x1 = x0; if (y1 < y0) y1 = y0;
    if (sc[0] == x0 && sc[1] == y0 && sc[2] == x1 && sc[3] == y1) return;
    rd_flush(); sc[0] = x0; sc[1] = y0; sc[2] = x1; sc[3] = y1; sciss();
}
void rd_fogcol(unsigned r, unsigned g, unsigned b)
{
    float n[4] = { (r & 255) / 255.0f, (g & 255) / 255.0f, (b & 255) / 255.0f, 1 };
    if (!memcmp(n, fogc, sizeof n)) return;
    rd_flush(); memcpy(fogc, n, sizeof n); glFogfv(GL_FOG_COLOR, fogc);
    rd_fog_black = !((r | g | b) & 255);
}
/* where fog starts and is full, in distance: Pinedra works it out from 1/w; the PC takes each vertex's own factor */
void rd_fogrange(float n, float f)
{
#ifdef CVX_PINEDRA
    if (n < f / 248) n = f / 248;                       /* the nearest entry of the game's table (njGenerateFogTable3) */
    static float was[2] = { -1, -1 };
    if (n == was[0] && f == was[1]) return;
    rd_flush(); was[0] = n; was[1] = f; glFogf(GL_FOG_START, n); glFogf(GL_FOG_END, f);
#endif
}
void rd_backcol(uint32_t c) { back[0] = (c >> 16 & 255) / 255.0f; back[1] = (c >> 8 & 255) / 255.0f; back[2] = (c & 255) / 255.0f; }

/* The shadows' count starts at 0. Pinedra clears it with the rest: a clear after drawing costs its GPU 2 ms. The PC does it before
   the shadows (rd_volume): with it here, its driver loses the whole frame in a hidden window. */
#ifdef CVX_PINEDRA
#define CLEAR_STENCIL_EARLY GL_STENCIL_BUFFER_BIT
#else
#define CLEAR_STENCIL_EARLY 0
#endif
void rd_clear(void)
{
    rd_flush();
#ifdef CVX_RECORD
    vis_frame();
#endif
    glDisable(GL_SCISSOR_TEST); glDepthMask(GL_TRUE); glClearColor(back[0], back[1], back[2], 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | CLEAR_STENCIL_EARLY); sciss(); gk_ok = 0;
}
void rd_begin(void)
{
    rd_nv = ni = run0 = 0; cur_ok = 0; floor_nv = kept = spent = 0; bars = 0;
    memset(&rd_stat, 0, sizeof rd_stat);
    rd_clear();
}

/* ---------------------------------------------------------------- textures */

/* Smaller copies for far surfaces, for solid textures: the GPU's texture reads are a third of its time, most of them for texels that
   shrinking skips. Not for textures with holes, whose edges would grow. CVX_MIPS=0: none. */
void rd_tex_image(int slot, const void *rgba, int w, int h, int mips)
{
    static int on = -1;
    if (on < 0) on = !(getenv("CVX_MIPS") && getenv("CVX_MIPS")[0] == '0');
    RDTex *t = &rd_tex[slot]; int fresh = !t->gl;
    rd_flush();
    if (fresh) glGenTextures(1, &t->gl);
    glBindTexture(GL_TEXTURE_2D, t->gl); gk_ok = 0;
    t->mips = mips && on && rgba && w >= 16 && h >= 16;
    params(slot, have[slot] ? have[slot] & 3 : 3); glTexParameteri(GL_TEXTURE_2D, GL_GENERATE_MIPMAP, t->mips);
    if (rgba && !fresh && t->w == w && t->h == h) glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    else glTexImage2D(GL_TEXTURE_2D, 0, rgba ? GL_RGBA8 : GL_RGB8, w, h, 0, rgba ? GL_RGBA : GL_RGB, GL_UNSIGNED_BYTE, rgba);
    t->w = w; t->h = h; t->us = t->vs = 1; t->uo = t->vo = 0; t->capture = 0;
    rd_stat.uploads++; rd_stat.tex_bytes += w * h * 4;
}

/* kind 0: 512 x 512 from the corner; kind 1: the console's 640 x 480 squeezed into 256 x 256, from line 30 */
void rd_capture(int slot, int kind)
{
    RDTex *t = &rd_tex[slot];
    rd_flush();
    /* kind 0 as large as what is copied: of a larger one the core loads the old frame first, for the rest of it. CVX_CAPW=0: not */
    static int exact = -1; if (exact < 0) exact = !(getenv("CVX_CAPW") && getenv("CVX_CAPW")[0] == '0');
    int w = kind || !exact ? 1024 : 512, h = kind || !exact ? 512 : H;
    if (!t->gl || t->w != w || t->h != h) rd_tex_image(slot, NULL, w, h, 0);
    glBindTexture(GL_TEXTURE_2D, t->gl); gk_ok = 0;
    t->capture = 1; if (h == H) params(slot, 3);
    /* Pinedra copies by the core, and copies this frame, only when no depth is held any more: else the CPU reads the frame before
       (50 ms a tick in 7030's scene). Nothing needs the depth after this: rd_clear() below. CVX_CAPZ=0: as it was. */
    static int told; if (!told++ && getenv("CVX_LOG")) fprintf(stderr, "a second view into a texture\n");
    static int early = -1; if (early < 0) early = !(getenv("CVX_CAPZ") && getenv("CVX_CAPZ")[0] == '0');
    if (early) { glDisable(GL_SCISSOR_TEST); glDepthMask(GL_TRUE); glStencilMask(255); glClear(GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT); sciss(); }
    glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, w < W ? w : W, H);
    t->capture = 1; t->cutout = 0; t->opaque = 1;
    t->us = 512.0f / w; t->uo = 0;
    if (kind) { t->vs = -480.0f / 512; t->vo = 450.0f / 512; }
    else { t->vs = -512.0f / h; t->vo = 480.0f / h; }
    rd_clear();
}

/* ---------------------------------------------------------------- shadow volumes: faces counted in the stencil buffer */

void rd_volume(int pass)
{
    rd_flush();
    switch (pass) {
    case 0:
        if (!CLEAR_STENCIL_EARLY) { glDisable(GL_SCISSOR_TEST); glClear(GL_STENCIL_BUFFER_BIT); sciss(); }
        glEnable(GL_STENCIL_TEST);                      /* every volume wipes its own count */
        glStencilMask(255); volume = 1;
        glColorMask(0, 0, 0, 0);
        break;
    case 1: glStencilFunc(GL_ALWAYS, 0, 255); glStencilOp(GL_KEEP, GL_KEEP, GL_INCR); break;
    case 2: glStencilFunc(GL_ALWAYS, 0, 255); glStencilOp(GL_KEEP, GL_KEEP, GL_DECR); break;
    case 3: glDisable(GL_STENCIL_TEST); glColorMask(1, 1, 1, 1); volume = 0; break;
    }
    gk_ok = 0;
}

static void rect(float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1, uint32_t c, RDKey k)
{
    RV *v = rd_vb + rd_nv; uint32_t *i, b = rd_nv;
    if (rd_nv + 4 > RD_VMAX) return;
    for (int n = 0; n < 4; n++) v[n] = (RV){ n & 1 ? x1 : x0, n & 2 ? y1 : y0, 0, 1, n & 1 ? u1 : u0, n & 2 ? v1 : v0, c, 255 };
    rd_nv += 4; i = rd_opaque(k, 6);
    i[0] = b; i[1] = b + 1; i[2] = b + 2; i[3] = b + 2; i[4] = b + 1; i[5] = b + 3;
}

/* What the volume covers loses level (0 to 255) of each colour; the count goes back to 0 for the next volume. */
void rd_volume_shade(float x0, float y0, float x1, float y1, unsigned level)
{
    RDKey k = { .s = { 0, RD_BLEND | RD_NOZW, BL_SUB, 0 } };
    rd_flush();
    glColorMask(1, 1, 1, 1); glDisable(GL_DEPTH_TEST);
    glStencilFunc(GL_NOTEQUAL, 0, 255); glStencilOp(GL_ZERO, GL_ZERO, GL_ZERO);
    rect(x0, y0, x1, y1, 0, 0, 0, 0, rd_rgba(level, level, level, 255), k);
    rd_flush();
    glEnable(GL_DEPTH_TEST); glColorMask(0, 0, 0, 0);
}

/* ---------------------------------------------------------------- the end of a frame */

/* The console showed 256 shades of each colour; MiSTer's analog output drops the last two of the eight bits, and dark rooms fall into
   bands that crawl as the light changes. With 0 to 3 added first, four neighbours share out what is dropped. Lines come in equal pairs:
   each field of an interlaced frame gets the whole pattern. */
int rd_dither;
static void dither(void)
{
    static const uint8_t step[4] = { 0, 2, 1, 3 }; RDKey k = { .s = { 257, RD_TEX | RD_BLEND | RD_NOZW, BL_ONEONE, 0 } };
    if (!rd_tex[257].gl) {
        uint8_t px[8][8][4];
        for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) {
            for (int c = 0; c < 3; c++) px[y][x][c] = step[(x + (y >> 1) * 2 + (y >> 2) + c) & 3];
            px[y][x][3] = 255;
        }
        rd_tex_image(257, px, 8, 8, 0);
    }
    glDisable(GL_SCISSOR_TEST); glDisable(GL_DEPTH_TEST);
    rect(0, 0, W, H, 0, 0, W / 8.0f, H / 8.0f, rd_rgba(255, 255, 255, 255), k);
    rd_flush(); glEnable(GL_DEPTH_TEST); sciss();
}
void rd_end(void)
{
    rd_flush();
    if (rd_dither) dither(); rd_stat.verts = rd_nv + spent;
}

/* ---------------------------------------------------------------- movies and shots */

void rd_quad_pixels(const void *px, int w, int h, float x0, float y0, float x1, float y1)
{
    int tw = 1, th = 1; float u, v; RDKey k = { .s = { 256, RD_TEX | RD_NOZW, 0, 3 } };
    while (tw < w) tw *= 2;
    while (th < h) th *= 2;
    if (rd_tex[256].w != tw || rd_tex[256].h != th) { void *z = calloc(tw * th, 4); rd_tex_image(256, z, tw, th, 0); free(z); }
    rd_flush(); glBindTexture(GL_TEXTURE_2D, rd_tex[256].gl); gk_ok = 0;
    if (px) glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px);
    /* as the console: the first pixel is the first texel, the texture's end lies one pixel beyond, and nothing outside w, h mixes in */
    u = 0.5f - 0.5f * (w - 1) / (x1 - x0); v = 0.5f - 0.5f * (h - 1) / (y1 - y0);
    rect(x0, y0, x1, y1, u / tw, v / th, (u + w - 1) / tw, (v + h - 1) / th, rd_rgba(255, 255, 255, 255), k);
    rd_flush();
}

void rd_shot(const char *name)
{
    static uint8_t px[W * H * 3]; FILE *f = fopen(name, "wb");
    if (!f) return;
    glPixelStorei(GL_PACK_ALIGNMENT, 1); glReadPixels(0, 0, W, H, GL_RGB, GL_UNSIGNED_BYTE, px);
    fprintf(f, "P6\n%d %d\n255\n", W, H);
    for (int y = H - 1; y >= 0; y--) fwrite(px + y * W * 3, 3, W, f);
    fclose(f);
}
