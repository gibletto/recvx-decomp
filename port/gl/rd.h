/* OpenGL 1.4 renderer interface. Vertices are in screen space. */
#ifndef CVX_RD_H
#define CVX_RD_H
#include <stdint.h>

/* window x, y and depth 0 to 1, each times w; w, the distance; texture; colour; fog (255: none) */
typedef struct { float x, y, z, w, u, v; uint32_t c; float f; } RV;

enum { RD_TEX = 1, RD_BLEND = 2, RD_LINE = 4, RD_NOZW = 8, RD_FOG = 16, RD_BRIGHT = 32 };
/* The console's colours have 128 as one, up to twice that, for textured pixels. Pinedra rounds a pixel to 8 bits before it doubles it
   (GL_RGB_SCALE): every second shade is gone, and gradients band. So colours go in as 255 for one, times RD_ONE, and only what is
   brighter than one keeps the console's numbers and is doubled (RD_BRIGHT). */
#ifndef RD_ONE                                           /* 1: all of it doubled by the GPU, to compare */
#define RD_ONE (255.0f / 128.0f)
#endif
/* blending, named after what it does to the frame */
enum { BL_NONE, BL_ALPHA, BL_ADD, BL_DARK, BL_ONEONE, BL_SUBEIGHTH, BL_INVALPHA, BL_SUB };

typedef union { struct { uint16_t tex; uint8_t flags; uint8_t blend : 4, clamp : 2; } s; uint32_t k; } RDKey;

extern RV *rd_vb;               /* this frame's vertices */
extern int rd_nv;               /* used; what is below it when a run is drawn must be final */
#define RD_VMAX (160 * 1024)
extern float rd_za, rd_zb;      /* a point's place in the depth range from its 1/z */
extern int rd_fog_black, rd_fog_on;

void rd_init(void);
void rd_begin(void);                                    /* a new frame: clear */
void rd_end(void);                                      /* everything drawn, before the swap */
uint32_t *rd_opaque(RDKey k, int n);                    /* room for n indices drawn in order */
uint32_t *rd_sorted(RDKey k, int n, int bin);           /* room for n indices drawn with the ordering table */
void rd_trim(int n);                                    /* give back n indices of the last room */
void rd_flush(void);
void rd_rewind(void);                                   /* between primitives: the vertices drawn already make room */
void rd_draw_sorted(void);
void rd_clear_sorted(void);
void rd_clear(void);                                    /* colour and depth, now */
void rd_scissor(int x0, int y0, int x1, int y1);
void rd_bars(int on);                                   /* a scene's black bars are closed */
void rd_fogcol(unsigned r, unsigned g, unsigned b);
void rd_fogrange(float n, float f);
void rd_backcol(uint32_t argb);
void rd_volume(int pass);                               /* 0 starts shadow volumes, 1 front faces, 2 back faces, 3 ends */
void rd_volume_shade(float x0, float y0, float x1, float y1, unsigned level);
void rd_quad_pixels(const void *rgba, int w, int h, float x0, float y0, float x1, float y1);   /* a movie's frame there; NULL: the last one again */
void rd_shot(const char *name);
extern int rd_dither;                                   /* MiSTer's analog output has 64 shades a colour: a fine pattern for the ones between */
void rd_sharp(int on);                                  /* textures without smoothing */

/* textures: one slot for each entry of the game's texture list */
typedef struct { unsigned gl; int w, h; uint8_t cutout, opaque, capture, mips; float us, uo, vs, vo; } RDTex;
enum { RD_BANKS = 258, RD_SLOTS = RD_BANKS + 16 };       /* from RD_BANKS: textures again, with another of the palettes (prim.c) */
extern RDTex rd_tex[RD_SLOTS];                          /* 256: a movie; 257: the pattern of rd_dither */
void rd_tex_image(int slot, const void *rgba, int w, int h, int mips);  /* mips: with smaller copies for far surfaces */
void rd_capture(int slot, int kind);                    /* the frame so far becomes this texture; the screen is cleared */

extern struct rd_stats { int draws, tris, verts, sorted, uploads, tex_bytes, states; } rd_stat;

/* depth: the console's 16-bit Z, larger nearer, in whole steps */
static inline float rd_depth(float iz)
{
    float z = -rd_zb * iz - rd_za;
    if (!(z > 0)) z = 0; else if (z > 65534.0f) z = 65534.0f;
    return 1.0f - (float)(int)z * (1.0f / 65535.0f);
}
static inline unsigned rd_b(float f) { int i = (int)f; return i < 0 ? 0 : i > 255 ? 255 : i; }
static inline uint32_t rd_rgba(unsigned r, unsigned g, unsigned b, unsigned a) { return r | g << 8 | b << 16 | a << 24; }
#endif
