/* 2D, sprite, line and texture drawing (Ps2AddPrim*). Replaces ps2_dummy.c, ps2_NaSystem.c and ps2_loadtim2.c. */
#include "../../../ps2/veronica/prog/ps2_dummy.h"
#include "../../../ps2/veronica/prog/ps2_loadtim2.h"
#include "../../../ps2/veronica/prog/ps2_NaDraw2D.h"
#include "../../../ps2/veronica/prog/ps2_NaMath.h"
#include "../../../ps2/veronica/prog/ps2_NaSystem.h"
#include "../../../ps2/veronica/prog/ps2_NaTextureFunction.h"
#include "../../../ps2/veronica/prog/ps2_sg_pad.h"
#include "../../../ps2/veronica/prog/main.h"
#include "rd.h"
#include "prim.h"
#include "mid.h"
#include "../sys/host.h"

/* ---- the console layer's variables that the game's files name */
void (*EorFunc)(), (*VsyncFunc)();
unsigned int Ps2_vcount, Ps2_njControl3D_flag, Ps2_sys_cnt, _nj_control_3d_flag_, Ps2_use_pt_flag;
unsigned char Ps2_DRAW_TMP[16384] __attribute__((aligned(64)));
NJS_SCREEN _nj_screen_;
NJS_VERTEX_BUF *_nj_vertex_buf_;
Uint8 *_BSG_END;
NJS_MATRIX crmat, lcmat[12];
float cmmat[2][16], mbuf[128][16];
unsigned int palbuf[4096];
unsigned char Ps2_tex_mem[10485760] __attribute__((aligned(64)));
unsigned char Ps2_PBUFF[1835008] __attribute__((aligned(64)));
unsigned char *Ps2_MOVIE = &Ps2_PBUFF[1179648];
float Ps2_shadow_vec[4], Ps2_shadow_fog, Ps2AddPrimPrio;
int Ps2_shadow_z, ViewType;
PS2_GS_SAVE Ps2_gs_save;
NJS_TEXMEMLIST *Ps2_now_tex;
unsigned int Ps2_now_bank, Ps2_albinoid_flag, Ps2_ice_flag, PS2_Render_tex_sub_flag, Ps2_tex_load_tp_cancel;
PS2_NJ_SAVE Ps2_nj_save_current;
extern float fNaFogNear, fNaFogFar;
extern unsigned int ulNaFogState, ulNaFogR, ulNaFogG, ulNaFogB;
extern float Ps2_zbuff_a, Ps2_zbuff_b;

int cvx_tex, cvx_blend = BL_ALPHA, cvx_clamp = 3;       /* the current texture's slot, the blending, the wrap mode */
static int cap_slot = -1;                               /* the slot made by PS2_Render_Tex_Sub */

/* ---------------------------------------------------------------- textures */

static struct { unsigned char stale, pal; int bank; unsigned hash; const void *surf; } ts[RD_SLOTS];
static unsigned pal_gen = 1, pal_seen[RD_SLOTS], swaps;
static struct { int of; unsigned used; } banks[RD_SLOTS - RD_BANKS];    /* the texture's slot + 1, and the frame + 1 it was last used in */

void cvx_tex_touch(NJS_TEXMEMLIST *t)
{
    int s = t - Ps2_tex_info;
    if (s < 0 || s > 255) return;
    ts[s].stale = 1; rd_tex[s].capture = 0;
    for (int i = 0; i < RD_SLOTS - RD_BANKS; i++) if (banks[i].of == s + 1) banks[i].of = 0;
}

static uint32_t fix(uint32_t c, int tcc)                /* alpha 128 is one on the console */
{
    unsigned a = c >> 24;
    a = !tcc || a >= 128 ? 255 : a * 2;
    return (c & 0xFFFFFF) | a << 24;
}

static void upload(int s, TIM2_PICTUREHEADER_EX *t, int bank)
{
    static uint32_t *px; static int cap;
    int w = t->ImageWidth, h = t->ImageHeight, n = w * h, i, shared = t->PictFormat >= 5 && t->PictFormat <= 8;
    const uint8_t *im = (const uint8_t *)t + 256; uint32_t pal[256]; unsigned lo = 0, mid = 0, hash = 2166136261u;
    int np = t->ImageType == 4 ? 16 : 256, tw = 1, th = 1; uint32_t *o;
    if (n <= 0 || w > 1024 || h > 1024) { fprintf(stderr, "texture %d: %d x %d\n", s, w, h); return; }
    if (t->ImageType == 4 || t->ImageType == 5) {
        const uint32_t *c = (const uint32_t *)(im + t->ImageSize);
        if (shared) c = palbuf + ((bank & 0x3F) << 4);  /* already in index order there */
        for (i = 0; i < np; i++) {
            unsigned k = shared || t->ClutSize <= 64 ? i : (i & ~0x18) | (i & 8) << 1 | (i & 16) >> 1;
            if (!shared && k * 4 >= t->ClutSize) { pal[i] = 0; continue; }
            pal[i] = fix(c[k], 1); hash = (hash ^ c[k]) * 16777619u;
        }
        if (shared && !ts[s].stale && ts[s].hash == hash && ts[s].bank == bank) return;
    }
    while (tw < w) tw *= 2;
    while (th < h) th *= 2;                             /* the console's texture positions count from the power of two, too */
    if (tw * th > cap) { free(px); px = malloc((cap = tw * th) * 4); }
    if (tw != w || th != h) memset(px, 0, tw * th * 4);
    for (int y = 0; y < h; y++) {
        o = px + y * tw; i = y * w;
        if (t->ImageType == 5) for (int x = 0; x < w; x++) o[x] = pal[im[i + x]];
        else if (t->ImageType == 4) for (int x = 0; x < w; x++) o[x] = pal[im[(i + x) >> 1] >> (((i + x) & 1) * 4) & 15];
        else if (t->ImageType == 2) for (int x = 0; x < w; x++) o[x] = im[(i + x) * 3] | im[(i + x) * 3 + 1] << 8 | im[(i + x) * 3 + 2] << 16 | 0xFF000000u;
        else for (int x = 0; x < w; x++) o[x] = fix(((const uint32_t *)im)[i + x], 0);
        for (int x = 0; x < w; x++) { unsigned a = o[x] >> 24; lo += a == 0; mid += a && a < 250; }
    }
    rd_tex_image(s, px, tw, th, !lo && !mid && !shared);
    rd_tex[s].opaque = !lo && !mid; rd_tex[s].cutout = !mid;
    ts[s].stale = 0; ts[s].hash = hash; ts[s].bank = bank; ts[s].pal = shared;
}

static void ready(int s, NJS_TEXMEMLIST *a)
{
    TIM2_PICTUREHEADER_EX *t = a->texinfo.texsurface.pSurface;
    if (rd_tex[s].capture) return;
    if (ts[s].stale || !rd_tex[s].gl) ts[s].stale = 1;
    else if (!ts[s].pal || (pal_seen[s] == pal_gen && ts[s].bank == a->bank)) return;
    upload(s, t, a->bank); pal_seen[s] = pal_gen;
}

/* A texture drawn with two palettes in one frame needs two images: what waits in the ordering table is drawn later, and on the console
   each draw there has its own palette (Ps2_ot_list's bank). The slot for this texture with its palette of now. */
static int bank_slot(int s, NJS_TEXMEMLIST *a)
{
    int i, n = RD_SLOTS - RD_BANKS, spare = -1;
    if (ts[s].stale || !rd_tex[s].gl || ts[s].bank == a->bank) return s;
    for (i = 0; i < n; i++) {
        if (banks[i].of == s + 1 && ts[RD_BANKS + i].bank == a->bank) break;
        if (banks[i].used != swaps + 1 && (spare < 0 || (banks[spare].of && (!banks[i].of || banks[i].used < banks[spare].used)))) spare = i;
    }
    if (i == n) {
        if (spare < 0) return s;
        i = spare; banks[i].of = s + 1; ts[RD_BANKS + i].stale = 1;
    }
    banks[i].used = swaps + 1;
    return RD_BANKS + i;
}

/* Textures go to the GPU's memory soon after the game has loaded them, a few a tick, and not all at once in the frame that first shows
   them. The game's copy is complete when njLoadTexture returns, and nothing changes it later. CVX_AHEAD=KB a tick (0: off). */
static void upload_ahead(void)
{
    static int most = -1, next, had; int room = most;
    if (most < 0) { const char *e = getenv("CVX_AHEAD"); room = most = (e ? atoi(e) : 256) * 1024; }
    had = rd_stat.tex_bytes; room -= had;               /* what this tick's frames had to load counts */
    for (int i = 0; i < 256 && room > 0; i++) {
        int s = (next + i) & 255; NJS_TEXMEMLIST *a = &Ps2_tex_info[s]; TIM2_PICTUREHEADER_EX *t;
        if (!ts[s].stale || rd_tex[s].capture || a->globalIndex == (Uint32)-1 || !(t = (void *)a->texinfo.texsurface.pSurface)) continue;
        if (a->texinfo.texsurface.Type >> 24 == 11 || memcmp(t->FileId, "TIM2", 4)) continue;
        ready(s, a); room = most - rd_stat.tex_bytes; next = s + 1;
    }
    if (getenv("CVX_TEXLOG") && rd_stat.tex_bytes) fprintf(stderr, "tick %d: textures %d KB in the frame, %d KB ahead\n", host_frame, had / 1024, (rd_stat.tex_bytes - had) / 1024);
}

int Ps2TexLoad(NJS_TEXMEMLIST *a)
{
    TIM2_PICTUREHEADER_EX *t; int s, paletted;
    if (!a || (unsigned)a < 0x10000 || !a->texinfo.texsurface.pSurface) return 0;
    s = a - Ps2_tex_info;
    if (s < 0 || s > 255) return 0;
    Ps2_now_tex = a; t = a->texinfo.texsurface.pSurface;
    paletted = t->ImageType == 4 || t->ImageType == 5;
    if (paletted && t->PictFormat >= 5 && t->PictFormat <= 8) { Ps2_now_bank = a->bank; s = bank_slot(s, a); }
    if (!paletted && PS2_Render_tex_sub_flag) {
        PS2_Render_tex_sub_flag = 0;
        cvx_tex = cap_slot >= 0 ? cap_slot : s;
        if (!rd_tex[cvx_tex].gl) { static const uint32_t z[4]; rd_tex_image(cvx_tex, z, 2, 2, 0); }
    } else { ready(s, a); cvx_tex = s; }
    /* the wrap bits: 0 repeat, 1 clamp */
    cvx_clamp = (t->ClampFlag & 1) | (t->ClampFlag >> 1 & 2);
    return 1;
}
int Ps2GlobalIndexTexLoad(unsigned int g) { int n = SearchNumber(g, -1); if (n >= 0) Ps2TexLoad(&Ps2_tex_info[n]); return n; }
void Ps2InitTexCache() {}

/* the game's palettes changed: the next use of a texture with a shared palette looks at its colours again */
int Send_1024_Clut_data(void *p, u_long adr) { (void)p; (void)adr; pal_gen++; return 0; }

void cvx_capture(NJS_TEXMEMLIST *a) { rd_capture(a - Ps2_tex_info, 0); cvx_state_dirty(); }
void PS2_Render_Tex_Sub() { PS2_Render_tex_sub_flag = 1; cap_slot = 255; rd_capture(255, 1); }
void StoreRenderTex(void *t) { MakeRenderTexHeader(t); }
u_long128 *MakeRenderTexHeader(void *p)
{
    TIM2_PICTUREHEADER_EX *t = p;
    memset(t, 0, 256); memcpy(t->FileId, "TIM2", 4);
    t->FormatVersion = 4; t->FormatId = 1; t->Pictures = 1;
    t->ImageSize = 1048576; t->TotalSize = t->ImageSize + 256; t->HeaderSize = 128; t->MipMapTextures = 1;
    t->ImageType = 3; t->ImageWidth = t->ImageHeight = 512;
    return (u_long128 *)((char *)p + 256);
}
void Tim2_Format_Check(void *t) { (void)t; }            /* only reordered pixels for the console's upload */

static void half(unsigned *c, unsigned n) { for (; n; n--, c++) { unsigned a = *c >> 24; *c = (*c & 0xFFFFFF) | ((a + 1) >> 1) << 24; } }
static void a4to8(unsigned *c, unsigned n) { for (; n; n--, c++) { unsigned a = *c >> 24; *c = (*c & 0xFFFFFF) | (a | a >> 4) << 24; } }
static void black0(unsigned *c, unsigned n) { for (; n; n--, c++) if (!(*c & 0xFFFFFF)) *c = 0; }
void Ps2AlphaIs000(unsigned *c, unsigned n) { black0(c, n); }
unsigned int Ps2AlphaIsHalf(unsigned *c, unsigned n) { half(c, n); return 0; }
unsigned int Ps2Alpha4to8(unsigned *c, unsigned n) { a4to8(c, n); return 0; }
int Ps2CheckTextureAlpha(void *p)
{
    TIM2_PICTUREHEADER_EX *t = p; unsigned *c = (unsigned *)((char *)p + t->ImageSize + 256), n = t->ClutSize >> 2, id;
    int shared = t->PictFormat >= 5 && t->PictFormat <= 8;
    if (t->ClutChange) return t->ClutChange;
    if (shared) black0(c, n);
    if (t->OrgColorType == 2) a4to8(c, n);
    if (t->OrgColorType == 2 || t->OrgColorType == 6) half(c, n);
    t->ClutChange = 0x8000;
    id = t->Gindex & 0xFFFFF;
    t->ClampFlag = id == 20500 || (id >= 15205 && id <= 15209) ? 0xFF000FF0 : 0xFF000FF5;
    return 0x8000;
}

/* ---------------------------------------------------------------- state */

static const struct { unsigned char s, d, b; } blends[] = {
    { 2, 7, BL_ONEONE }, { 5, 11, BL_SUBEIGHTH }, { 8, 3, BL_ALPHA }, { 8, 6, BL_ALPHA }, { 8, 10, BL_ADD }, { 9, 6, BL_ALPHA },
    { 9, 10, BL_ADD }, { 11, 3, BL_DARK }, { 11, 6, BL_DARK }, { 11, 10, BL_DARK }, { 11, 11, BL_NONE } };

void njColorBlendingModeSys(int s, int d)
{
    int last = Ps2_nj_save_current.set_last ? d : s;
    Ps2_gs_save.mode_bk[0] = s; Ps2_gs_save.mode_bk[1] = d; Ps2_gs_save.set_last = Ps2_nj_save_current.set_last;
    if (last == 0) { cvx_blend = BL_INVALPHA; return; }
    if (last == 1) { cvx_blend = BL_ALPHA; return; }
    if (s < 2 || d < 2) return;
    for (unsigned i = 0; i < sizeof blends / sizeof *blends; i++) if (blends[i].s == s && blends[i].d == d) { cvx_blend = blends[i].b; return; }
    /* the console stopped with a message here */
    static unsigned long seen[13];
    if (s < 13 && d < 32 && !(seen[s] >> d & 1)) { seen[s] |= 1ul << d; fprintf(stderr, "blending %d %d has no equal\n", s, d); }
}
void njColorBlendingMode(Int t, Int m)
{
    Ps2_nj_save_current.mode_bk[t] = m; Ps2_nj_save_current.set_last = t; Ps2_nj_save_current.dc_alpha = 0;
    njColorBlendingModeSys(Ps2_nj_save_current.mode_bk[0], Ps2_nj_save_current.mode_bk[1]);
}
void njGetSystemAttr(NJS_SYS_ATTR *a) { *(PS2_NJ_SAVE *)a = Ps2_nj_save_current; }
void njSetSystemAttr(NJS_SYS_ATTR *a) { Ps2_nj_save_current = *(PS2_NJ_SAVE *)a; }
void njSetBackColor(Uint32 a, Uint32 b, Uint32 c) { (void)b; (void)c; rd_backcol(a); }
void njUserClipping(Int mode, NJS_POINT2 *p)
{
    if (mode == 2) rd_scissor(p[0].x * 32, p[0].y * 32, p[1].x * 32 + 33, p[1].y * 32 + 33);
    else rd_scissor(0, 0, 640, 480);
}
void Ps2SetFogColor() { rd_fogcol(ulNaFogR, ulNaFogG, ulNaFogB); }
void Ps2SetFogColorSys(unsigned r, unsigned g, unsigned b) { rd_fogcol(r, g, b); }
void Ps2ScreenClear() { rd_clear(); }
void njSetTextureMemorySize(Uint32 n) {}
void njSetVertexBuffer(Uint32 *b, Sint32 n) {}
void njInitVertexBuffer(Sint32 a, Sint32 b, Sint32 c, Sint32 d, Sint32 e) {}
void njWaitVSync(void) {}
void njExitSystem(void) {}
void njTextureFilterMode(Int m) { Ps2_nj_save_current.mode = m; }
void njPolygonCullingMode(Int m) {}
void njTextureShadingMode(Int m) {}
void njSetCheapShadowMode(Int m) {}
void njChangeSystem(Int a, Int b, Int c) {}
void njAdjustDisplay(Sint32 x, Sint32 y) {}
void njSetBorderColor(Uint32 c) {}
void SyncPath() {}

/* ---------------------------------------------------------------- primitives */

void cvx_state_dirty(void) {}

/* prim: the console's primitive register, from bit 47 */
#define TYPE(p) ((int)((p) >> 47) & 7)
#define GOURAUD ((u_long)1 << 50)
#define TEXTURED ((u_long)1 << 51)
#define FOGGED ((u_long)1 << 52)
#define TRANS ((u_long)1 << 53)

/* the state of a draw, and whether it goes through the ordering table */
RDKey cvx_key(u_long prim, int *sorted, int solid)
{
    RDKey k = { .k = 0 }; int tex = (prim & TEXTURED) != 0, trans = (prim & TRANS) != 0;
    if (tex && trans && Ps2_use_pt_flag) trans = 0;
    *sorted = trans;
    if (tex) { k.s.flags |= RD_TEX; k.s.tex = cvx_tex; k.s.clamp = trans ? 3 : cvx_clamp; }
    if (trans) {
        k.s.flags |= RD_BLEND; k.s.blend = cvx_blend;
        /* the console writes depth where the result's alpha is at least one: a whole draw or none of it here */
        if (!(solid && (!tex || rd_tex[cvx_tex].cutout))) k.s.flags |= RD_NOZW;
    }
    if ((prim & FOGGED) && !rd_fog_black && ulNaFogState) { k.s.flags |= RD_FOG; rd_fogrange(fNaFogNear, fNaFogFar); }
    return k;
}

int cvx_bin(float z)
{
    int o = (int)z;
    if (Ps2_ice_flag && Ps2_now_tex) {
        unsigned id = Ps2_now_tex->globalIndex & 0xFFFFF;
        o >>= (id >= 26510 && id <= 26614) || id == 107170 ? 12 : 4;
    } else o >>= 4;
    return o < 0 ? 0 : o > 4095 ? 4095 : o;
}

typedef union { float f[4]; int i[4]; unsigned u[4]; } Q;

enum { P2D, P3D, PEX, P1P, PEXI };

static void add_window(u_long prim, const void *dp, unsigned num, int kind)
{
    const Q *p = dp; int type = TYPE(prim), tex = (prim & TEXTURED) != 0, fog = (prim & FOGGED) != 0, sorted, solid = 1;
    unsigned i, n; int base = rd_nv; float zsum = 0, last = 0; uint32_t *o; RV *v = rd_vb + base;
    uint8_t kick[1024]; float zz[1024];
    if (tex && !Ps2_now_tex) return;
    if (!num || num > 1024 || base + num * 2 > RD_VMAX) return;
    RDTex *t = &rd_tex[cvx_tex];
    /* bit 55: texture positions in sixteenths of a texel. Those calls, and textured 2D fans, aim at texel centres from the
       console's pixel corners, half a pixel from ours. */
    int fst = tex && (prim >> 55 & 1), half = fst || (kind == P2D && tex && type == 5);
    float fu = 1.0f / (16 * (t->w ? t->w : 1)), fv = 1.0f / (16 * (t->h ? t->h : 1));
    float one = 1, top = 0;
    if (tex) {
        for (i = 0; i < num; i++) for (int j = 0; j < 3; j++) { float c = kind <= P3D ? (float)(p[i * 3 + 1].u[j] & 255) : p[i * 3 + 1].f[j]; if (c > top) top = c; }
        if (top * RD_ONE < 256) one = RD_ONE;
    }
    for (i = 0; i < num; i++, p += 3, v++) {
        float r, g, b, a, x = p[2].f[0] - 1728.0f, y = p[2].f[1] - 1808.0f, z = p[2].f[2], q = p[0].f[2], sz, m = 1;
        if (kind == P2D) {
            sz = z != 0 ? Ps2_zbuff_a + Ps2_zbuff_b / z : 65534.0f; kick[i] = 0;
            if (!tex || !(q > 0)) q = 1;
        } else {
            sz = -Ps2_zbuff_b * q - Ps2_zbuff_a;
            kick[i] = p[0].u[3] == 0x8000 || z < 1.0f || z > 65534.0f || !(q > 0);
            if (!(q > 0)) q = 1;
        }
        if (!(sz > 0)) sz = 0; else if (sz > 65534.0f) sz = 65534.0f;
        zz[i] = last = sz; zsum += sz;
        if (kind <= P3D) { r = p[1].u[0] & 255; g = p[1].u[1] & 255; b = p[1].u[2] & 255; a = p[1].u[3] & 255; } /* the chip takes 8 bits */
        else { r = p[1].f[0]; g = p[1].f[1]; b = p[1].f[2]; a = p[1].f[3]; }
        if (a < 127) solid = 0;
        v->f = fog ? p[2].f[3] : 255.0f;
        if (fog && rd_fog_black) m = v->f * (1.0f / 255.0f);
        m *= one;
        v->x = x; v->y = y; v->z = 1.0f - (float)(int)sz * (1.0f / 65535.0f); v->w = q;
        v->c = rd_rgba(rd_b(r * m), rd_b(g * m), rd_b(b * m), rd_b(a * 2));
        if (half) { v->x += 0.49f; v->y += 0.49f; }
        if (fst) { v->u = (p[0].i[0] & 0x3FFF) * fu; v->v = (p[0].i[1] & 0x3FFF) * fv; }
        else if (tex) { v->u = p[0].f[0] / q * t->us + t->uo; v->v = p[0].f[1] / q * t->vs + t->vo; } else v->u = v->v = 0;
    }
    RDKey k = cvx_key(prim, &sorted, solid);
    if (tex && one == 1) k.s.flags |= RD_BRIGHT;
    if (type == 0 || type == 7) return;
    rd_nv = base + num; v = rd_vb + base;
    if (type == 1 || type == 2) {
        k.s.flags |= RD_LINE; n = type == 1 ? num / 2 * 2 : (num - 1) * 2;
        if (num < 2) return;
        o = sorted ? rd_sorted(k, n, cvx_bin(kind == P2D ? last : zsum / num)) : rd_opaque(k, n);
        for (i = 0; i < n; i++) o[i] = base + (type == 1 ? i : (i + 1) / 2);
        return;
    }
    if (type == 6) {                                    /* two corners a sprite; colour, fog and depth are the second's */
        n = num / 2; if (!n) return;
        o = sorted ? rd_sorted(k, n * 6, cvx_bin(kind == P2D ? last : zsum / num)) : rd_opaque(k, n * 6);
        RV *w = rd_vb + rd_nv; unsigned made = 0;
        for (i = 0; i < n; i++) {
            RV *a = v + i * 2, *b = a + 1;
            if (kick[i * 2 + 1]) continue;
            a->z = b->z; a->w = b->w; a->c = b->c; a->f = b->f;
            w[0] = *b; w[0].y = a->y; w[0].v = a->v; w[1] = *a; w[1].y = b->y; w[1].v = b->v;
            unsigned A = a - rd_vb, B = A + 1, C = w - rd_vb, D = C + 1;
            o[0] = A; o[1] = C; o[2] = D; o[3] = D; o[4] = C; o[5] = B;
            o += 6; w += 2; made++; rd_nv += 2;
        }
        if (made < n) rd_trim((n - made) * 6);
        return;
    }
    if (num < 3) return;
    n = type == 3 ? num / 3 : num - 2;
    int each = kind == PEXI && sorted && ViewType < 3 && num > 3 && type == 4, made = 0, bin;
    int flat = !(prim & GOURAUD);
    if (flat) { for (i = 1; i < num; i++) if (v[i].c != v[0].c) break; if (i == num) flat = 0; }
    if (flat && rd_nv + n * 3 > RD_VMAX) flat = 0;
    bin = cvx_bin(kind == P2D ? last : kind == P1P ? Ps2AddPrimPrio : zsum / num);
    if (kind == P1P && Ps2_albinoid_flag) sorted = 0;
    if (!each) o = sorted ? rd_sorted(k, n * 3, bin) : rd_opaque(k, n * 3);
    for (i = 0; i < n; i++) {
        unsigned a, b, c;
        if (type == 3) { a = i * 3; b = a + 1; c = a + 2; } else if (type == 4) { a = i; b = i + 1; c = i + 2; } else { a = 0; b = i + 1; c = i + 2; }
        if (kick[c]) continue;
        if (each) {
            float z0 = zz[a], z1 = zz[b], z2 = zz[c], m;
            if (ViewType == 0) { m = z0 < z1 ? z0 : z1; if (z2 < m) m = z2; }
            else if (ViewType == 1) m = (z0 + z1 + z2) * (1.0f / 3);
            else { m = z0 > z1 ? z0 : z1; if (z2 > m) m = z2; }
            o = rd_sorted(k, 3, cvx_bin(m));
        }
        if (flat) {
            RV *w = rd_vb + rd_nv; uint32_t col = v[c].c;
            w[0] = v[a]; w[1] = v[b]; w[2] = v[c]; w[0].c = w[1].c = col;
            o[0] = rd_nv; o[1] = rd_nv + 1; o[2] = rd_nv + 2; rd_nv += 3;
        } else { o[0] = base + a; o[1] = base + b; o[2] = base + c; }
        o += 3; made++;
    }
    if (!each && made < (int)n) rd_trim((n - made) * 3);
}

/* drawn up in window coordinates with 1/w, made final once the corners copied from others are there too */
static int is_late; static void late_keep(u_long, const void *, unsigned, int);
static void add(u_long prim, const void *dp, unsigned num, int kind)
{
    if (is_late) late_keep(prim, dp, num, kind);
    rd_rewind();
    int i = rd_nv;
    add_window(prim, dp, num, kind);
    for (; i < rd_nv; i++) { RV *v = &rd_vb[i]; float w = 1.0f / v->w; v->x *= w; v->y *= w; v->z *= w; v->w = w; }
}

void Ps2AddPrim(u_long prim, void *dp, unsigned n, unsigned d3) { add(prim, dp, n, d3 ? P3D : P2D); }
void Ps2AddPrim2D(u_long prim, void *dp, unsigned n) { add(prim, dp, n, P2D); }
void Ps2AddPrim3D(u_long prim, void *dp, unsigned n) { add(prim, dp, n, P3D); }
void Ps2AddPrim3DEx(u_long prim, void *dp, unsigned n) { add(prim, dp, n, PEX); }
void Ps2AddPrim3DEx1P(u_long prim, void *dp, unsigned n) { add(prim, dp, n, P1P); }
void Ps2AddPrim3DExI(u_long prim, void *dp, unsigned n) { add(prim, dp, n, PEXI); }

void Ps2ClearOT() { rd_clear_sorted(); }
void Ps2DrawOTag() { rd_draw_sorted(); }
void Ps2DrawOTagI() { rd_draw_sorted(); }

/* ---------------------------------------------------------------- shadow volumes */

float cvx_vol[4];                                       /* what this volume's faces cover, in pixels: cnk.c */
static int vol;                                         /* in one: 1 front faces, 2 back faces */
void Ps2ShadowStart() { rd_volume(0); }
void Ps2ShadowMain0()
{
    Ps2_shadow_vec[0] = Ps2_shadow_vec[1] = 65536.0f; Ps2_shadow_vec[2] = Ps2_shadow_vec[3] = -65536.0f;
    cvx_vol[0] = cvx_vol[1] = 1e9f; cvx_vol[2] = cvx_vol[3] = -1e9f;
    vol = 1; rd_volume(1);
}
void Ps2ShadowMain1() { rd_flush(); vol = 2; rd_volume(2); }
void Ps2ShadowEnd() { rd_volume(3); vol = 0; }
void Ps2ShadowDraw()
{
    float *b = Ps2_shadow_vec;
    int bad = Ps2_shadow_z;
    for (int i = 0; i < 4; i++) if (!(b[i] >= 1536.0f && b[i] < 2560.0f)) bad = 1;
    /* a volume that isn't shaded still has to leave the count at 0, where it counted */
    if (bad) {
        float x0 = cvx_vol[0] > 1 ? cvx_vol[0] - 1 : 0, y0 = cvx_vol[1] > 1 ? cvx_vol[1] - 1 : 0, x1 = cvx_vol[2] < 639 ? cvx_vol[2] + 1 : 640, y1 = cvx_vol[3] < 479 ? cvx_vol[3] + 1 : 480;
        if (x0 < x1 && y0 < y1) rd_volume_shade(x0, y0, x1, y1, 0);
        return;
    }
    /* a face counts 32, and the console scaled the count by the fog: 3/16 of it over 128 */
    rd_volume_shade(b[0] - 1728, b[1] - 1808, b[2] - 1728, b[3] - 1808, ((unsigned)Ps2_shadow_fog * 3 / 16) * 32 / 128);
}

/* ---------------------------------------------------------------- the frame */

void null_func() {}
void Ps2InitFunc() { EorFunc = VsyncFunc = null_func; }
void njSetEORFunction(void (*f)(void)) { EorFunc = f ? f : null_func; }
void njSetVSyncFunction(void (*f)(void)) { VsyncFunc = f ? f : null_func; }

void ExitHandler(void);
int vsync_func(int n)
{
    Ps2_vcount++;
    if ((sys->tk_flg & 0x80) && (sys->gm_flg & 0x80000000) && sys->time < 216000000) sys->time++;
    return 0;
}

/* ---- what is drawn after the main sequence: texts, bars. Kept to be shown again in the next frame between two ticks */
#define SAVED(X) X(Ps2_now_tex) X(cvx_tex) X(cvx_blend) X(cvx_clamp) X(Ps2_zbuff_a) X(Ps2_zbuff_b) X(Ps2_use_pt_flag) X(Ps2AddPrimPrio) X(Ps2_albinoid_flag) X(Ps2_ice_flag) \
    X(ViewType) X(ulNaFogState) X(fNaFogNear) X(fNaFogFar)
#define FIELD(v) __typeof__(v) v;
struct state { SAVED(FIELD) };
static void get_state(struct state *s) {
#define GET(v) s->v = v;
    SAVED(GET) }
static void set_state(const struct state *s) {
#define SET(v) v = s->v;
    SAVED(SET) }
static struct { struct state s; u_long prim; int at; unsigned num; int kind; } late[512]; static int nlate, lateq, cvx_late_other; static Q lateb[24576];

void cvx_late_model(void) { if (is_late) cvx_late_other = 1; }          /* a model there: not kept, so no frame between */
static void late_keep(u_long prim, const void *dp, unsigned num, int kind)
{
    if (num > 1024) return;
    if (nlate == 512 || lateq + num * 3 > 24576) { cvx_late_other = 1; return; }
    get_state(&late[nlate].s); late[nlate].prim = prim; late[nlate].at = lateq; late[nlate].num = num; late[nlate].kind = kind; nlate++;
    memcpy(lateb + lateq, dp, num * 3 * sizeof(Q)); lateq += num * 3;
}
static void late_again(void)
{
    struct state s; get_state(&s);
    for (int i = 0; i < nlate; i++) { set_state(&late[i].s); add(late[i].prim, lateb + late[i].at, late[i].num, late[i].kind); }
    set_state(&s);
}

/* The drawing block of the game's main sequence may run twice, for 60 fps (mid.c). Some effects do their work while they
   are drawn (bhDrawEffect calls ef_fnc and ef_Zanzo), and the characters are drawn with the room's lights halved: what the first
   run changed is put back. CVX_TWICE=1 tests that it leaves no trace: the same image twice, the first thrown away. */
extern uint64_t cvx_seed(void); extern void cvx_reseed(uint64_t); extern void bhSetLight(void); extern struct O_WORK *ef_Zanzo[6]; extern int pl_sleep_cnt;
static struct { O_WRK slot[512]; int flg[512]; void *zanzo[6]; uint64_t seed; int sleep; } keep;
static int mids;
int cvx_60;                                                             /* asked for: host.c, the menu's line or CVX_60=1 */
int cvx_passes(void)
{
    static int twice = -1; if (twice < 0) twice = getenv("CVX_TWICE") != NULL;
    mids = cvx_60 && cvx_mid_ready(swaps) && !cvx_late_other && host_can60();
    host_half(mids);
    if (!mids && !twice) return 1;
    for (int i = 0; i < 512; i++) { keep.flg[i] = eff[i].flg; if (eff[i].flg & 3) keep.slot[i] = eff[i]; }
    memcpy(keep.zanzo, ef_Zanzo, sizeof keep.zanzo); keep.seed = cvx_seed(); keep.sleep = pl_sleep_cnt;
    if (mids) { cvx_mid_begin(); bhSetLight(); }
    return 2;
}
/* before the room is drawn: the bars that will be drawn over it (bhDrawCinesco) leave less than a hundredth of it. CVX_BARS=0: not */
void cvx_bars(void)
{
    static int on = -1; if (on < 0) on = !(getenv("CVX_BARS") && getenv("CVX_BARS")[0] == '0');
    rd_bars(on && sys->cine_an > 0.995f && !(sys->cb_flg & 0x40));
}
void cvx_between(void)
{
    if (mids) late_again();
    Ps2DrawOTag(); Ps2ClearOT(); rd_end();
    if (mids) for (int n = host_swap_mid(); n > 0; n--) vsync_func(0);
    rd_begin();
    for (int i = 0; i < 512; i++) { if (keep.flg[i] & 3) eff[i] = keep.slot[i]; else eff[i].flg = keep.flg[i]; }     /* a free slot is cleared when it is taken */
    memcpy(ef_Zanzo, keep.zanzo, sizeof keep.zanzo); cvx_reseed(keep.seed); pl_sleep_cnt = keep.sleep;
    if (mids) cvx_mid_end();
    bhSetLight();
}
/* the main sequence's own frame is drawn; what comes now until the swap is drawn over it */
void cvx_done(void) { if (cvx_60) { cvx_mid_keep(swaps); is_late = 1; nlate = lateq = cvx_late_other = 0; } }

void Ps2SwapDBuff()
{
    int n;
    host_mark(0); is_late = 0;
    Ps2DrawOTag(); Ps2ClearOT();
    upload_ahead(); rd_end();
    host_mark(2);
    EorFunc();
    for (n = host_swap(); n > 0; n--) vsync_func(0);    /* the display frames since the last one: 2 at full speed */
    Ps2_vcount = 0;
    VsyncFunc();
    rd_begin(); swaps++;
}

void PS2_jikken() { pdGetPeripheral(PDD_PORT_A0); Ps2SwapDBuff(); }

void Ps2Init()
{
    Ps2_tex_buff = Ps2_tex_mem;
    host_video(); rd_init();
    Pad_init();
    Ps2InitFunc();
    njColorBlendingMode(0, 8); njColorBlendingMode(1, 6); njUserClipping(0, NULL);
    _Make_SinTable();
    rd_begin();
}
void njInitSystem(Int a, Int b, Int c) { Ps2Init(); }
