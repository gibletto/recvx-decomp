/* MPEG-2 video decoder (ISO/IEC 13818-2). Supports what the game's movies need: main profile, progressive, no field
   prediction or field DCT. m2_picture returns -1 for unsupported streams. NEON and C output is identical. */
#include "mpeg2.h"
#include <stdlib.h>
#include <string.h>
#if defined(__ARM_NEON) && !defined(M2_NO_NEON)
#include <arm_neon.h>
#define NEON 1
#endif

#define ALWAYS static inline __attribute__((always_inline))

typedef struct { uint8_t *mem, *p[3]; } Frame;
typedef struct { int8_t v; uint8_t len; } V;
typedef struct { uint8_t run, level, len; } RL;     /* len counts the sign */
enum { EOB = 64, ESC = 65, BAD = 66 };              /* in run */
enum { MB_INTRA = 1, MB_PAT = 2, MB_BACK = 4, MB_FWD = 8, MB_QUANT = 16 };

struct M2 {
    const uint8_t *p; uint32_t pos, end;            /* the bits: place and end */
    int w, h, mbw, mbh, stride, seq, errors;
    Frame f[3]; int cur, fwd, bwd;                  /* two references and one more; -1: none */
    int type, fcode[2][2], dcprec, qtype, ivf, alt, cmv;
    int qs, pmv[2][2], dc[3];
    uint8_t mat[2][64], w8[2][64];                  /* matrices by line, and in the order of the scan; 0 intra */
    uint8_t to[64];                                 /* the scan's place in the block, which is kept on its side */
    int16_t b[64] __attribute__((aligned(16)));
};

/* ---------------------------------------------------------------- tables */

static const uint8_t zigzag[64] = {
    0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5, 12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6, 7, 14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63 };
static const uint8_t altscan[64] = {
    0, 8, 16, 24, 1, 9, 2, 10, 17, 25, 32, 40, 48, 56, 57, 49, 41, 33, 26, 18, 3, 11, 4, 12, 19, 27, 34, 42, 50, 58, 35, 43,
    51, 59, 20, 28, 5, 13, 6, 14, 21, 29, 36, 44, 52, 60, 37, 45, 53, 61, 22, 30, 7, 15, 23, 31, 38, 46, 54, 62, 39, 47, 55, 63 };
static const uint8_t intra_mat[64] = {
    8, 16, 19, 22, 26, 27, 29, 34, 16, 16, 22, 24, 27, 29, 34, 37, 19, 22, 26, 27, 29, 34, 34, 38, 22, 22, 26, 27, 29, 34, 37, 40,
    22, 26, 27, 29, 32, 35, 40, 48, 26, 27, 29, 32, 35, 40, 48, 58, 26, 27, 29, 34, 38, 46, 56, 69, 27, 29, 35, 38, 46, 56, 69, 83 };
static const uint8_t qscale1[32] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 10, 12, 14, 16, 18, 20, 22, 24, 28, 32, 36, 40, 44, 48, 52, 56, 64, 72, 80, 88, 96, 104, 112 };

typedef struct { const char *c; int v; } Code;
static const Code c_inc[] = {
    { "1", 1 }, { "011", 2 }, { "010", 3 }, { "0011", 4 }, { "0010", 5 }, { "00011", 6 }, { "00010", 7 }, { "0000111", 8 }, { "0000110", 9 },
    { "00001011", 10 }, { "00001010", 11 }, { "00001001", 12 }, { "00001000", 13 }, { "00000111", 14 }, { "00000110", 15 }, { "0000010111", 16 },
    { "0000010110", 17 }, { "0000010101", 18 }, { "0000010100", 19 }, { "0000010011", 20 }, { "0000010010", 21 }, { "00000100011", 22 },
    { "00000100010", 23 }, { "00000100001", 24 }, { "00000100000", 25 }, { "00000011111", 26 }, { "00000011110", 27 }, { "00000011101", 28 },
    { "00000011100", 29 }, { "00000011011", 30 }, { "00000011010", 31 }, { "00000011001", 32 }, { "00000011000", 33 }, { "00000001000", 34 }, { 0 } };
static const Code c_type[3][12] = {
    { { "1", MB_INTRA }, { "01", MB_INTRA | MB_QUANT }, { 0 } },
    { { "1", MB_FWD | MB_PAT }, { "01", MB_PAT }, { "001", MB_FWD }, { "00011", MB_INTRA }, { "00010", MB_FWD | MB_PAT | MB_QUANT },
      { "00001", MB_PAT | MB_QUANT }, { "000001", MB_INTRA | MB_QUANT }, { 0 } },
    { { "10", MB_FWD | MB_BACK }, { "11", MB_FWD | MB_BACK | MB_PAT }, { "010", MB_BACK }, { "011", MB_BACK | MB_PAT }, { "0010", MB_FWD },
      { "0011", MB_FWD | MB_PAT }, { "00011", MB_INTRA }, { "00010", MB_FWD | MB_BACK | MB_PAT | MB_QUANT }, { "000011", MB_FWD | MB_PAT | MB_QUANT },
      { "000010", MB_BACK | MB_PAT | MB_QUANT }, { "000001", MB_INTRA | MB_QUANT }, { 0 } } };
static const Code c_cbp[] = {
    { "111", 60 }, { "1101", 4 }, { "1100", 8 }, { "1011", 16 }, { "1010", 32 }, { "10011", 12 }, { "10010", 48 }, { "10001", 20 }, { "10000", 40 },
    { "01111", 28 }, { "01110", 44 }, { "01101", 52 }, { "01100", 56 }, { "01011", 1 }, { "01010", 61 }, { "01001", 2 }, { "01000", 62 },
    { "001111", 24 }, { "001110", 36 }, { "001101", 3 }, { "001100", 63 }, { "0010111", 5 }, { "0010110", 9 }, { "0010101", 17 }, { "0010100", 33 },
    { "0010011", 6 }, { "0010010", 10 }, { "0010001", 18 }, { "0010000", 34 }, { "00011111", 7 }, { "00011110", 11 }, { "00011101", 19 },
    { "00011100", 35 }, { "00011011", 13 }, { "00011010", 49 }, { "00011001", 21 }, { "00011000", 41 }, { "00010111", 14 }, { "00010110", 50 },
    { "00010101", 22 }, { "00010100", 42 }, { "00010011", 15 }, { "00010010", 51 }, { "00010001", 23 }, { "00010000", 43 }, { "00001111", 25 },
    { "00001110", 37 }, { "00001101", 26 }, { "00001100", 38 }, { "00001011", 29 }, { "00001010", 45 }, { "00001001", 53 }, { "00001000", 57 },
    { "00000111", 30 }, { "00000110", 46 }, { "00000101", 54 }, { "00000100", 58 }, { "000000111", 31 }, { "000000110", 47 }, { "000000101", 55 },
    { "000000100", 59 }, { "000000011", 27 }, { "000000010", 39 }, { "000000001", 0 }, { 0 } };
static const Code c_mv[] = {                        /* the sign follows, but for 0 */
    { "1", 0 }, { "01", 1 }, { "001", 2 }, { "0001", 3 }, { "000011", 4 }, { "0000101", 5 }, { "0000100", 6 }, { "0000011", 7 }, { "000001011", 8 },
    { "000001010", 9 }, { "000001001", 10 }, { "0000010001", 11 }, { "0000010000", 12 }, { "0000001111", 13 }, { "0000001110", 14 },
    { "0000001101", 15 }, { "0000001100", 16 }, { 0 } };
static const Code c_dcy[] = {
    { "100", 0 }, { "00", 1 }, { "01", 2 }, { "101", 3 }, { "110", 4 }, { "1110", 5 }, { "11110", 6 }, { "111110", 7 }, { "1111110", 8 },
    { "11111110", 9 }, { "111111110", 10 }, { "111111111", 11 }, { 0 } };
static const Code c_dcc[] = {
    { "00", 0 }, { "01", 1 }, { "10", 2 }, { "110", 3 }, { "1110", 4 }, { "11110", 5 }, { "111110", 6 }, { "1111110", 7 }, { "11111110", 8 },
    { "111111110", 9 }, { "1111111110", 10 }, { "1111111111", 11 }, { 0 } };

/* Coefficients: run * 100 + level. The codes of 13 bits and more, and some others, are in both tables. */
#define RLV(r, l) ((r) * 100 + (l))
static const Code c_both[] = {
    { "000001", ESC * 100 },
    { "000000011100", RLV(3, 3) }, { "000000010010", RLV(4, 3) }, { "000000011110", RLV(6, 2) }, { "000000010101", RLV(7, 2) }, { "000000010001", RLV(8, 2) },
    { "000000011111", RLV(17, 1) }, { "000000011010", RLV(18, 1) }, { "000000011001", RLV(19, 1) }, { "000000010111", RLV(20, 1) }, { "000000010110", RLV(21, 1) },
    { "0000000010110", RLV(1, 6) }, { "0000000010101", RLV(1, 7) }, { "0000000010100", RLV(2, 5) }, { "0000000010011", RLV(3, 4) }, { "0000000010010", RLV(5, 3) },
    { "0000000010001", RLV(9, 2) }, { "0000000010000", RLV(10, 2) }, { "0000000011111", RLV(22, 1) }, { "0000000011110", RLV(23, 1) },
    { "0000000011101", RLV(24, 1) }, { "0000000011100", RLV(25, 1) }, { "0000000011011", RLV(26, 1) },
    { "00000000011111", RLV(0, 16) }, { "00000000011110", RLV(0, 17) }, { "00000000011101", RLV(0, 18) }, { "00000000011100", RLV(0, 19) },
    { "00000000011011", RLV(0, 20) }, { "00000000011010", RLV(0, 21) }, { "00000000011001", RLV(0, 22) }, { "00000000011000", RLV(0, 23) },
    { "00000000010111", RLV(0, 24) }, { "00000000010110", RLV(0, 25) }, { "00000000010101", RLV(0, 26) }, { "00000000010100", RLV(0, 27) },
    { "00000000010011", RLV(0, 28) }, { "00000000010010", RLV(0, 29) }, { "00000000010001", RLV(0, 30) }, { "00000000010000", RLV(0, 31) },
    { "000000000011000", RLV(0, 32) }, { "000000000010111", RLV(0, 33) }, { "000000000010110", RLV(0, 34) }, { "000000000010101", RLV(0, 35) },
    { "000000000010100", RLV(0, 36) }, { "000000000010011", RLV(0, 37) }, { "000000000010010", RLV(0, 38) }, { "000000000010001", RLV(0, 39) },
    { "000000000010000", RLV(0, 40) }, { "000000000011111", RLV(1, 8) }, { "000000000011110", RLV(1, 9) }, { "000000000011101", RLV(1, 10) },
    { "000000000011100", RLV(1, 11) }, { "000000000011011", RLV(1, 12) }, { "000000000011010", RLV(1, 13) }, { "000000000011001", RLV(1, 14) },
    { "0000000000010011", RLV(1, 15) }, { "0000000000010010", RLV(1, 16) }, { "0000000000010001", RLV(1, 17) }, { "0000000000010000", RLV(1, 18) },
    { "0000000000010100", RLV(6, 3) }, { "0000000000011010", RLV(11, 2) }, { "0000000000011001", RLV(12, 2) }, { "0000000000011000", RLV(13, 2) },
    { "0000000000010111", RLV(14, 2) }, { "0000000000010110", RLV(15, 2) }, { "0000000000010101", RLV(16, 2) }, { "0000000000011111", RLV(27, 1) },
    { "0000000000011110", RLV(28, 1) }, { "0000000000011101", RLV(29, 1) }, { "0000000000011100", RLV(30, 1) }, { "0000000000011011", RLV(31, 1) }, { 0 } };
static const Code c_rl0[] = {
    { "10", EOB * 100 }, { "11", RLV(0, 1) }, { "011", RLV(1, 1) }, { "0100", RLV(0, 2) }, { "0101", RLV(2, 1) }, { "00101", RLV(0, 3) }, { "00111", RLV(3, 1) },
    { "00110", RLV(4, 1) }, { "000110", RLV(1, 2) }, { "000111", RLV(5, 1) }, { "000101", RLV(6, 1) }, { "000100", RLV(7, 1) }, { "0000110", RLV(0, 4) },
    { "0000100", RLV(2, 2) }, { "0000111", RLV(8, 1) }, { "0000101", RLV(9, 1) }, { "00100110", RLV(0, 5) }, { "00100001", RLV(0, 6) },
    { "00100101", RLV(1, 3) }, { "00100100", RLV(3, 2) }, { "00100111", RLV(10, 1) }, { "00100011", RLV(11, 1) }, { "00100010", RLV(12, 1) },
    { "00100000", RLV(13, 1) }, { "0000001010", RLV(0, 7) }, { "0000001100", RLV(1, 4) }, { "0000001011", RLV(2, 3) }, { "0000001111", RLV(4, 2) },
    { "0000001001", RLV(5, 2) }, { "0000001110", RLV(14, 1) }, { "0000001101", RLV(15, 1) }, { "0000001000", RLV(16, 1) },
    { "000000011101", RLV(0, 8) }, { "000000011000", RLV(0, 9) }, { "000000010011", RLV(0, 10) }, { "000000010000", RLV(0, 11) },
    { "000000011011", RLV(1, 5) }, { "000000010100", RLV(2, 4) }, { "0000000011010", RLV(0, 12) }, { "0000000011001", RLV(0, 13) },
    { "0000000011000", RLV(0, 14) }, { "0000000010111", RLV(0, 15) }, { 0 } };
static const Code c_rl1[] = {
    { "0110", EOB * 100 }, { "10", RLV(0, 1) }, { "010", RLV(1, 1) }, { "110", RLV(0, 2) }, { "00101", RLV(2, 1) }, { "0111", RLV(0, 3) }, { "00111", RLV(3, 1) },
    { "000110", RLV(4, 1) }, { "00110", RLV(1, 2) }, { "000111", RLV(5, 1) }, { "0000110", RLV(6, 1) }, { "0000100", RLV(7, 1) }, { "11100", RLV(0, 4) },
    { "0000111", RLV(2, 2) }, { "0000101", RLV(8, 1) }, { "1111000", RLV(9, 1) }, { "11101", RLV(0, 5) }, { "000101", RLV(0, 6) }, { "1111001", RLV(1, 3) },
    { "00100110", RLV(3, 2) }, { "1111010", RLV(10, 1) }, { "00100001", RLV(11, 1) }, { "00100101", RLV(12, 1) }, { "00100100", RLV(13, 1) },
    { "000100", RLV(0, 7) }, { "00100111", RLV(1, 4) }, { "11111100", RLV(2, 3) }, { "11111101", RLV(4, 2) }, { "000000100", RLV(5, 2) },
    { "000000101", RLV(14, 1) }, { "000000111", RLV(15, 1) }, { "0000001101", RLV(16, 1) }, { "1111011", RLV(0, 8) }, { "1111100", RLV(0, 9) },
    { "00100011", RLV(0, 10) }, { "00100010", RLV(0, 11) }, { "00100000", RLV(1, 5) }, { "0000001100", RLV(2, 4) }, { "11111010", RLV(0, 12) },
    { "11111011", RLV(0, 13) }, { "11111110", RLV(0, 14) }, { "11111111", RLV(0, 15) }, { 0 } };

static V t_inc[2048], t_type[3][64], t_cbp[512], t_mv[1024], t_dcy[512], t_dcc[1024];
static RL t_hi[2][1024], t_lo[2][512];              /* by the first 10 bits; by 16 bits when the first 7 are 0 */

static void vlc(V *t, int bits, const Code *c)
{
    for (int i = 0; i < 1 << bits; i++) t[i] = (V){ -1, 0 };
    for (; c->c; c++) {
        int n = strlen(c->c), a = strtol(c->c, NULL, 2) << (bits - n);
        for (int i = 0; i < 1 << (bits - n); i++) t[a + i] = (V){ c->v, n };
    }
}
static void rl(int t, const Code *c)
{
    for (; c->c; c++) {
        int n = strlen(c->c), a = strtol(c->c, NULL, 2) << (16 - n), run = c->v / 100;
        RL e = { run, c->v % 100, n + (run < 64) };
        for (int i = a; i < a + (1 << (16 - n)); i++) if (i < 0x200) t_lo[t][i] = e; else t_hi[t][i >> 6] = e;
    }
}
static void tables(void)
{
    if (t_inc[1024].len) return;
    vlc(t_type[0], 6, c_type[0]); vlc(t_type[1], 6, c_type[1]); vlc(t_type[2], 6, c_type[2]);
    vlc(t_cbp, 9, c_cbp); vlc(t_mv, 10, c_mv); vlc(t_dcy, 9, c_dcy); vlc(t_dcc, 10, c_dcc);
    memset(t_hi, BAD, sizeof t_hi); memset(t_lo, BAD, sizeof t_lo);
    rl(0, c_both); rl(1, c_both); rl(0, c_rl0); rl(1, c_rl1);
    vlc(t_inc, 11, c_inc);
}

/* ---------------------------------------------------------------- bits: at least 25 good ones at the top */

ALWAYS uint32_t peek_at(const uint8_t *p, uint32_t pos)
{
    uint32_t v; memcpy(&v, p + (pos >> 3), 4); return __builtin_bswap32(v) << (pos & 7);
}
ALWAYS uint32_t peek(const M2 *m) { return peek_at(m->p, m->pos); }
ALWAYS unsigned bits(M2 *m, int n) { unsigned v = peek(m) >> (32 - n); m->pos += n; return v; }     /* n from 1 to 25 */
ALWAYS int code(M2 *m, const V *t, int n) { V e = t[peek(m) >> (32 - n)]; m->pos += e.len; return e.v; }

/* ---------------------------------------------------------------- inverse DCT: 13-bit constants, 3 more bits kept between the passes */

enum { K1 = 11363, K2 = 10703, K3 = 9633, K5 = 6437, K6 = 4433, K7 = 2260 };    /* sqrt(2) cos(n pi / 16) */

#ifdef NEON
ALWAYS void pass(int16x8_t *r, int last)
{
    static const int16_t k[8] = { K1, K3, K5, K7, K2, K6, 0, 0 };
    int16x4_t o = vld1_s16(k), e = vld1_s16(k + 4), out[8][2];
    for (int h = 0; h < 2; h++) {
#define X(n) (h ? vget_high_s16(r[n]) : vget_low_s16(r[n]))
        int16x4_t x0 = X(0), x1 = X(1), x2 = X(2), x3 = X(3), x4 = X(4), x5 = X(5), x6 = X(6), x7 = X(7);
#undef X
        int32x4_t e0 = vshlq_n_s32(vaddl_s16(x0, x4), 13), e1 = vshlq_n_s32(vsubl_s16(x0, x4), 13);
        int32x4_t e2 = vmlal_lane_s16(vmull_lane_s16(x2, e, 0), x6, e, 1), e3 = vmlsl_lane_s16(vmull_lane_s16(x2, e, 1), x6, e, 0);
        if (last) { int32x4_t half = vdupq_n_s32(1 << 18); e0 = vaddq_s32(e0, half); e1 = vaddq_s32(e1, half); }
        int32x4_t a0 = vaddq_s32(e0, e2), a3 = vsubq_s32(e0, e2), a1 = vaddq_s32(e1, e3), a2 = vsubq_s32(e1, e3);
        int32x4_t o0 = vmlal_lane_s16(vmlal_lane_s16(vmlal_lane_s16(vmull_lane_s16(x1, o, 0), x3, o, 1), x5, o, 2), x7, o, 3);
        int32x4_t o1 = vmlsl_lane_s16(vmlsl_lane_s16(vmlsl_lane_s16(vmull_lane_s16(x1, o, 1), x3, o, 3), x5, o, 0), x7, o, 2);
        int32x4_t o2 = vmlal_lane_s16(vmlal_lane_s16(vmlsl_lane_s16(vmull_lane_s16(x1, o, 2), x3, o, 0), x5, o, 3), x7, o, 1);
        int32x4_t o3 = vmlsl_lane_s16(vmlal_lane_s16(vmlsl_lane_s16(vmull_lane_s16(x1, o, 3), x3, o, 2), x5, o, 1), x7, o, 0);
#define P(n, a, op, b) out[n][h] = last ? vshrn_n_s32(op(a, b), 16) : vqrshrn_n_s32(op(a, b), 10)
        P(0, a0, vaddq_s32, o0); P(7, a0, vsubq_s32, o0); P(1, a1, vaddq_s32, o1); P(6, a1, vsubq_s32, o1);
        P(2, a2, vaddq_s32, o2); P(5, a2, vsubq_s32, o2); P(3, a3, vaddq_s32, o3); P(4, a3, vsubq_s32, o3);
#undef P
    }
    for (int n = 0; n < 8; n++) { r[n] = vcombine_s16(out[n][0], out[n][1]); if (last) r[n] = vshrq_n_s16(r[n], 3); }
}
static void idct(int16_t *b, uint8_t *d, int st, int add)
{
    int16x8_t r[8];
    for (int i = 0; i < 8; i++) r[i] = vld1q_s16(b + i * 8);
    pass(r, 0);
    int16x8x2_t a = vtrnq_s16(r[0], r[1]), c = vtrnq_s16(r[2], r[3]), e = vtrnq_s16(r[4], r[5]), g = vtrnq_s16(r[6], r[7]);
#define T(x, y) vtrnq_s32(vreinterpretq_s32_s16(x), vreinterpretq_s32_s16(y))
    int32x4x2_t p = T(a.val[0], c.val[0]), q = T(a.val[1], c.val[1]), s = T(e.val[0], g.val[0]), t = T(e.val[1], g.val[1]);
#undef T
#define L(x, y) vreinterpretq_s16_s32(vcombine_s32(vget_low_s32(x), vget_low_s32(y)))
#define H(x, y) vreinterpretq_s16_s32(vcombine_s32(vget_high_s32(x), vget_high_s32(y)))
    r[0] = L(p.val[0], s.val[0]); r[1] = L(q.val[0], t.val[0]); r[2] = L(p.val[1], s.val[1]); r[3] = L(q.val[1], t.val[1]);
    r[4] = H(p.val[0], s.val[0]); r[5] = H(q.val[0], t.val[0]); r[6] = H(p.val[1], s.val[1]); r[7] = H(q.val[1], t.val[1]);
#undef L
#undef H
    pass(r, 1);
    if (add) for (int i = 0; i < 8; i++, d += st) vst1_u8(d, vqmovun_s16(vreinterpretq_s16_u16(vaddw_u8(vreinterpretq_u16_s16(r[i]), vld1_u8(d)))));
    else for (int i = 0; i < 8; i++, d += st) vst1_u8(d, vqmovun_s16(r[i]));
}
static void flat(int v, uint8_t *d, int st, int add)
{
    int16x8_t k = vdupq_n_s16(v);
    if (add) for (int i = 0; i < 8; i++, d += st) vst1_u8(d, vqmovun_s16(vreinterpretq_s16_u16(vaddw_u8(vreinterpretq_u16_s16(k), vld1_u8(d)))));
    else for (int i = 0; i < 8; i++, d += st) vst1_u8(d, vqmovun_s16(k));
}
#else
ALWAYS int u8(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }
ALWAYS int s16(int v) { return v < -32768 ? -32768 : v > 32767 ? 32767 : v; }
ALWAYS void pass(const int16_t *x, int16_t *o, int os, int last)
{
#define S(v) (last ? (v) >> 19 : s16(((v) + 512) >> 10))
    int half = last ? 1 << 18 : 0, e0 = (x[0] + x[32]) * 8192 + half, e1 = (x[0] - x[32]) * 8192 + half;
    int e2 = x[16] * K2 + x[48] * K6, e3 = x[16] * K6 - x[48] * K2;
    int a0 = e0 + e2, a3 = e0 - e2, a1 = e1 + e3, a2 = e1 - e3;
    int o0 = x[8] * K1 + x[24] * K3 + x[40] * K5 + x[56] * K7, o1 = x[8] * K3 - x[24] * K7 - x[40] * K1 - x[56] * K5;
    int o2 = x[8] * K5 - x[24] * K1 + x[40] * K7 + x[56] * K3, o3 = x[8] * K7 - x[24] * K5 + x[40] * K3 - x[56] * K1;
    o[0] = S(a0 + o0); o[os * 7] = S(a0 - o0); o[os] = S(a1 + o1); o[os * 6] = S(a1 - o1);
    o[os * 2] = S(a2 + o2); o[os * 5] = S(a2 - o2); o[os * 3] = S(a3 + o3); o[os * 4] = S(a3 - o3);
#undef S
}
static void idct(int16_t *b, uint8_t *d, int st, int add)
{
    int16_t t[64], r[64];
    for (int i = 0; i < 8; i++) pass(b + i, t + i * 8, 1, 0);
    for (int i = 0; i < 8; i++) pass(t + i, r + i, 8, 1);
    for (int y = 0; y < 8; y++, d += st) for (int x = 0; x < 8; x++) d[x] = u8(r[y * 8 + x] + (add ? d[x] : 0));
}
static void flat(int v, uint8_t *d, int st, int add)
{
    for (int y = 0; y < 8; y++, d += st) for (int x = 0; x < 8; x++) d[x] = u8(v + (add ? d[x] : 0));
}
#endif

/* ---------------------------------------------------------------- motion compensation: w is 16 or 8, half is x | y << 1 */

ALWAYS void mc_do(uint8_t *d, const uint8_t *s, int st, int w, int h, int half, int avg)
{
#ifdef NEON
#define OUT8(v) do { uint8x8_t v_ = v; vst1_u8(d, avg ? vrhadd_u8(v_, vld1_u8(d)) : v_); } while (0)
#define OUT16(v) do { uint8x16_t v_ = v; vst1q_u8(d, avg ? vrhaddq_u8(v_, vld1q_u8(d)) : v_); } while (0)
    if (half < 3) {
        int o = half == 1 ? 1 : st;
        for (; h--; d += st, s += st)
            if (w == 16) { if (half) OUT16(vrhaddq_u8(vld1q_u8(s), vld1q_u8(s + o))); else OUT16(vld1q_u8(s)); }
            else { if (half) OUT8(vrhadd_u8(vld1_u8(s), vld1_u8(s + o))); else OUT8(vld1_u8(s)); }
    } else if (w == 16) {
        uint8x16_t a = vld1q_u8(s), b = vld1q_u8(s + 1);
        uint16x8_t l = vaddl_u8(vget_low_u8(a), vget_low_u8(b)), r = vaddl_u8(vget_high_u8(a), vget_high_u8(b));
        for (; h--; d += st) {
            s += st; a = vld1q_u8(s); b = vld1q_u8(s + 1);
            uint16x8_t l1 = vaddl_u8(vget_low_u8(a), vget_low_u8(b)), r1 = vaddl_u8(vget_high_u8(a), vget_high_u8(b));
            OUT16(vcombine_u8(vrshrn_n_u16(vaddq_u16(l, l1), 2), vrshrn_n_u16(vaddq_u16(r, r1), 2)));
            l = l1; r = r1;
        }
    } else {
        uint16x8_t l = vaddl_u8(vld1_u8(s), vld1_u8(s + 1));
        for (; h--; d += st) {
            s += st;
            uint16x8_t l1 = vaddl_u8(vld1_u8(s), vld1_u8(s + 1));
            OUT8(vrshrn_n_u16(vaddq_u16(l, l1), 2));
            l = l1;
        }
    }
#undef OUT8
#undef OUT16
#else
    for (; h--; d += st, s += st) for (int x = 0; x < w; x++) {
        int v = half == 0 ? s[x] : half == 1 ? (s[x] + s[x + 1] + 1) >> 1 : half == 2 ? (s[x] + s[x + st] + 1) >> 1 : (s[x] + s[x + 1] + s[x + st] + s[x + st + 1] + 2) >> 2;
        d[x] = avg ? (d[x] + v + 1) >> 1 : v;
    }
#endif
}
typedef void MC(uint8_t *d, const uint8_t *s, int st, int h);
#define MCF(w, half, avg) static void mc_##w##_##half##_##avg(uint8_t *d, const uint8_t *s, int st, int h) { mc_do(d, s, st, w, h, half, avg); }
#define MCS(w, avg) MCF(w, 0, avg) MCF(w, 1, avg) MCF(w, 2, avg) MCF(w, 3, avg)
MCS(16, 0) MCS(16, 1) MCS(8, 0) MCS(8, 1)
#define MCR(w, avg) { mc_##w##_0_##avg, mc_##w##_1_##avg, mc_##w##_2_##avg, mc_##w##_3_##avg }
static MC *const mcs[2][2][4] = { { MCR(16, 0), MCR(16, 1) }, { MCR(8, 0), MCR(8, 1) } };

static void predict(M2 *m, const Frame *r, int mx, int my, const int *mv, int avg)
{
    int st = m->stride, x = mv[0], y = mv[1], lx = mx * 32, ly = my * 32;
    /* a damaged vector may point outside the picture */
    if (lx + x < 0) x = -lx; else if (lx + x > (m->mbw - 1) * 32) x = (m->mbw - 1) * 32 - lx;
    if (ly + y < 0) y = -ly; else if (ly + y > (m->mbh - 1) * 32) y = (m->mbh - 1) * 32 - ly;
    lx += x; ly += y;
    mcs[0][avg][(lx & 1) | (ly & 1) << 1](m->f[m->cur].p[0] + my * 16 * st + mx * 16, r->p[0] + (ly >> 1) * st + (lx >> 1), st, 16);
    lx = mx * 16 + x / 2; ly = my * 16 + y / 2; st >>= 1;
    for (int c = 1; c < 3; c++)
        mcs[1][avg][(lx & 1) | (ly & 1) << 1](m->f[m->cur].p[c] + my * 8 * st + mx * 8, r->p[c] + (ly >> 1) * st + (lx >> 1), st, 8);
}

/* ---------------------------------------------------------------- blocks */

/* One block's coefficients into the picture; 0 if they are damaged. c: 0 luma, 1 and 2 chroma. */
ALWAYS int block(M2 *m, int intra, int c, uint8_t *d, int st)
{
    const uint8_t *p = m->p, *w = m->w8[!intra], *to = m->to; const RL *hi, *lo;
    uint32_t pos = m->pos, b; int i, sum, v, s, qs = m->qs, n = 0; int16_t *f = m->b;

    if (intra) {
        V e; int z;
        b = peek_at(p, pos); e = c ? t_dcc[b >> 22] : t_dcy[b >> 23]; z = e.v; pos += e.len;
        if (z > 0) {
            v = b << e.len >> (32 - z); pos += z;
            m->dc[c] += v >> (z - 1) ? v : v - (1 << z) + 1;
        }
        f[0] = sum = m->dc[c] << (3 - m->dcprec);
        i = 0; hi = t_hi[m->ivf]; lo = t_lo[m->ivf];
    } else {
        i = -1; sum = 0; hi = t_hi[0]; lo = t_lo[0];
        b = peek_at(p, pos);
        if (b >> 31) {                              /* a first 0, 1 has a shorter code */
            s = (int32_t)(b << 1) >> 31; pos += 2; i = 0;
            v = (3 * w[0] * qs) >> 5; f[0] = sum = (v ^ s) - s;
        }
    }
    for (;;) {
        RL e; unsigned k;
        b = peek_at(p, pos); k = b >> 16; e = k >= 0x200 ? hi[k >> 6] : lo[k];
        if (e.run < 64) {
            pos += e.len; v = e.level; s = (int32_t)(b << (e.len - 1)) >> 31; i += e.run + 1;
        } else if (e.run == EOB) { pos += e.len; break; }
        else if (e.run == ESC) {
            i += (b >> 20 & 63) + 1; v = (int32_t)(b << 12) >> 20; s = v >> 31; v = (v ^ s) - s; pos += 24;
        } else goto bad;
        if (i > 63) goto bad;
        v = intra ? (v * w[i] * qs) >> 4 : ((2 * v + 1) * w[i] * qs) >> 5;
        if (v > 2047 - s) v = 2047 - s;
        v = (v ^ s) - s; f[to[i]] = v; sum ^= v; n |= i;
    }
    m->pos = pos;
    if (!intra && i < 0) goto bad;
    /* Mismatch control: an even sum changes the last coefficient. With only the first one there it matters just when that rounds at a half. */
    if (!(sum & 1)) { if (n || (f[0] & 7) == 4) { f[63] ^= 1; n = 1; } }
    if (n) { idct(f, d, st, !intra); memset(f, 0, 128); }
    else { flat((f[0] + 4) >> 3, d, st, !intra); f[0] = 0; }
    return 1;
bad:
    memset(f, 0, 128); return 0;
}
static __attribute__((noinline)) int block_i(M2 *m, int c, uint8_t *d, int st) { return block(m, 1, c, d, st); }
static __attribute__((noinline)) int block_p(M2 *m, int c, uint8_t *d, int st) { return block(m, 0, c, d, st); }

/* ---------------------------------------------------------------- slices */

static int vector(M2 *m, int dir)
{
    for (int a = 0; a < 2; a++) {
        int r = m->fcode[dir][a] - 1, v = code(m, t_mv, 10), lim = 16 << r;
        if (v < 0) return 0;
        if (v) {
            int neg = bits(m, 1);
            if (r) v = ((v - 1) << r) + bits(m, r) + 1;
            v = m->pmv[dir][a] + (neg ? -v : v);
            m->pmv[dir][a] = v < -lim ? v + lim * 2 : v >= lim ? v - lim * 2 : v;
        }
    }
    return 1;
}
static void motion(M2 *m, int x, int y, int how, int mv[2][2])
{
    if (how & MB_FWD) predict(m, &m->f[m->fwd], x, y, mv[0], 0);
    if (how & MB_BACK) predict(m, &m->f[m->bwd], x, y, mv[1], (how & MB_FWD) != 0);
}

static int slice(M2 *m, int row)
{
    static int still[2][2]; int at = row * m->mbw - 1, first = 1, how = 0;
    if (row >= m->mbh) return 0;
    m->dc[0] = m->dc[1] = m->dc[2] = 128 << m->dcprec; memset(m->pmv, 0, sizeof m->pmv);
    m->qs = bits(m, 5); m->qs = m->qtype ? qscale1[m->qs] : m->qs * 2;
    while (bits(m, 1)) { m->pos += 8; if (m->pos >= m->end) return 0; }
    do {
        int inc = 0, k, t, x, y, cbp;
        if (m->pos >= m->end) return 0;
        while ((k = code(m, t_inc, 11)) == 34) { inc += 33; if (m->pos >= m->end) return 0; }
        if (k < 0) return 0;
        inc += k;
        if (at + inc >= m->mbw * m->mbh) return 0;
        if (!first && inc > 1) {
            /* left out: a P picture copies, a B picture goes on with the same motion */
            if (m->type == 1 || (m->type == 3 && !(how & (MB_FWD | MB_BACK)))) return 0;
            m->dc[0] = m->dc[1] = m->dc[2] = 128 << m->dcprec;
            if (m->type == 2) memset(m->pmv, 0, sizeof m->pmv);
            for (; inc > 1; inc--) { at++; if (m->type == 2) motion(m, at % m->mbw, at / m->mbw, MB_FWD, still); else motion(m, at % m->mbw, at / m->mbw, how, m->pmv); }
            at++;
        } else at += inc;
        first = 0; x = at % m->mbw; y = at / m->mbw;
        if ((t = code(m, t_type[m->type - 1], 6)) < 0) return 0;
        if (t & MB_QUANT) { m->qs = bits(m, 5); m->qs = m->qtype ? qscale1[m->qs] : m->qs * 2; }
        uint8_t *d = m->f[m->cur].p[0] + y * 16 * m->stride + x * 16; int st = m->stride;
        how = t;
        if (t & MB_INTRA) {
            if (m->cmv) { if (!vector(m, 0)) return 0; m->pos++; } else memset(m->pmv, 0, sizeof m->pmv);
            if (!block_i(m, 0, d, st) || !block_i(m, 0, d + 8, st) || !block_i(m, 0, d + st * 8, st) || !block_i(m, 0, d + st * 8 + 8, st)) return 0;
            for (int c = 1; c < 3; c++) if (!block_i(m, c, m->f[m->cur].p[c] + y * 4 * st + x * 8, st >> 1)) return 0;
            continue;
        }
        m->dc[0] = m->dc[1] = m->dc[2] = 128 << m->dcprec;
        if ((t & MB_FWD) && !vector(m, 0)) return 0;
        if ((t & MB_BACK) && !vector(m, 1)) return 0;
        if (m->type == 2 && !(t & MB_FWD)) memset(m->pmv, 0, sizeof m->pmv);
        cbp = 0; if (t & MB_PAT && (cbp = code(m, t_cbp, 9)) <= 0) return 0;
        motion(m, x, y, m->type == 2 ? MB_FWD : t, m->pmv);
        for (int n = 0; n < 4; n++) if (cbp & 32 >> n) if (!block_p(m, 0, d + (n >> 1) * 8 * st + (n & 1) * 8, st)) return 0;
        for (int c = 1; c < 3; c++) if (cbp & 4 >> c) if (!block_p(m, c, m->f[m->cur].p[c] + y * 4 * st + x * 8, st >> 1)) return 0;
    } while (peek(m) >> 9);                         /* 23 zero bits: the next start code */
    return 1;
}

/* ---------------------------------------------------------------- headers */

static int sized(M2 *m, int w, int h)
{
    if (m->w == w && m->h == h) return 1;
    if (w < 16 || h < 16 || w > 720 || h > 576) return 0;
    m->w = w; m->h = h; m->mbw = (w + 15) / 16; m->mbh = (h + 15) / 16; m->stride = m->mbw * 16;
    for (int i = 0; i < 3; i++) {
        size_t n = m->stride * m->mbh * 16; Frame *f = &m->f[i];
        free(f->mem);
        if (!(f->mem = malloc(n * 3 / 2 + 64))) { m->w = 0; return 0; }
        f->p[0] = (uint8_t *)(((uintptr_t)f->mem + 63) & ~(uintptr_t)63); f->p[1] = f->p[0] + n; f->p[2] = f->p[1] + n / 4;
        memset(f->p[0], 16, n); memset(f->p[1], 128, n / 2);
    }
    m->fwd = m->bwd = -1;
    return 1;
}
static void matrix(M2 *m, uint8_t *t) { for (int i = 0; i < 64; i++) t[zigzag[i]] = bits(m, 8); }
static void show(const M2 *m, int i, M2Pic *o)
{
    const Frame *f = &m->f[i]; *o = (M2Pic){ f->p[0], f->p[1], f->p[2], m->w, m->h, m->stride };
}

int m2_picture(M2 *m, const uint8_t *p, int n, int skip_b, M2Pic *out)
{
    int ready = 0, ret = 0;
    m->p = p; m->end = n * 8;
    for (int i = 0; i + 4 <= n; i++) {
        if (p[i + 2] > 1) { i += 2; continue; }
        if (p[i] || p[i + 1] || p[i + 2] != 1) continue;
        int c = p[i + 3]; m->pos = (i + 4) * 8;
        if (c == 0xB3) {
            int w = bits(m, 12), h = bits(m, 12);
            m->pos += 38;                           /* aspect, rate, bit rate, marker, buffer, constrained */
            if (bits(m, 1)) matrix(m, m->mat[0]); else memcpy(m->mat[0], intra_mat, 64);
            if (bits(m, 1)) matrix(m, m->mat[1]); else memset(m->mat[1], 16, 64);
            if (!sized(m, w, h)) return -1;
            m->seq = 1;
        } else if (c == 0 && m->seq) {
            m->pos += 10; m->type = bits(m, 3); m->seq = 2;
            if (m->type < 1 || m->type > 3) return 0;
            /* no picture before it to go by: after a cut in the stream */
            if ((m->type > 1 && m->bwd < 0) || (m->type == 3 && m->fwd < 0)) return 0;
            if (m->type == 3 && skip_b) return 2;
        } else if (c == 0xB5) switch (bits(m, 4)) {
            case 1: m->pos += 9; if (bits(m, 2) != 1) return -1; break;     /* 4:2:0 */
            case 3:
                for (int k = 0; k < 2; k++) if (bits(m, 1)) matrix(m, m->mat[k]);
                break;
            case 8:
                for (int k = 0; k < 4; k++) m->fcode[k >> 1][k & 1] = bits(m, 4);
                m->dcprec = bits(m, 2);
                if (bits(m, 2) != 3) return -1;                             /* a field */
                m->pos++; if (!bits(m, 1)) return -1;                       /* field prediction or DCT */
                m->cmv = bits(m, 1); m->qtype = bits(m, 1); m->ivf = bits(m, 1); m->alt = bits(m, 1);
                for (int k = 0; k < 4; k++) if (m->fcode[k >> 1][k & 1] < 1 || m->fcode[k >> 1][k & 1] > 9) m->fcode[k >> 1][k & 1] = 1;
                if (m->seq == 2) m->seq = 3;
                break;
            }
        else if (c >= 1 && c <= 0xAF && m->seq >= 3) {
            if (!ready) {
                const uint8_t *scan = m->alt ? altscan : zigzag;
                for (int k = 0; k < 64; k++) { m->to[k] = scan[k] >> 3 | (scan[k] & 7) << 3; m->w8[0][k] = m->mat[0][scan[k]]; m->w8[1][k] = m->mat[1][scan[k]]; }
                for (m->cur = 0; m->cur == m->fwd || m->cur == m->bwd; m->cur++) {}
                if (m->type != 3) {                                         /* the newer reference is next to show, this one takes its place */
                    if (m->bwd >= 0) { show(m, m->bwd, out); ret = 1; }
                    m->fwd = m->bwd; m->bwd = m->cur;
                } else { show(m, m->cur, out); ret = 1; }
                ready = 1;
            }
            if (!slice(m, c - 1)) m->errors++;
            if (m->pos / 8 > (uint32_t)i + 4) i = m->pos / 8 - 1;
            if (i >= n) break;
        }
    }
    if (m->seq > 1) m->seq = 1;
    return ret;
}
int m2_flush(M2 *m, M2Pic *out)
{
    if (m->bwd < 0) return 0;
    show(m, m->bwd, out); m->fwd = m->bwd = -1; return 1;
}
int m2_errors(const M2 *m) { return m->errors; }
M2 *m2_open(void)
{
    static M2 one, *m = &one;                       /* one movie at a time */
    memset(m, 0, sizeof *m); m->fwd = m->bwd = -1; tables();
    return m;
}
void m2_close(M2 *m) { if (m) { for (int i = 0; i < 3; i++) free(m->f[i].mem); memset(m, 0, sizeof *m); } }

/* ---------------------------------------------------------------- colour: BT.601, each chroma sample for four pixels as on the console */

enum { KY = 9538, KRV = 6537, KGU = 1605, KGV = 3330, KBU = 8263 };     /* 1.164, 1.596, 0.392, 0.813, 2.017, giving 5 bits below the point */

void m2_rgba(const M2Pic *p, uint8_t *out)
{
    for (int y = 0; y < p->h; y++, out += p->w * 4) {
        const uint8_t *l = p->y + y * p->stride, *u = p->cb + (y >> 1) * (p->stride >> 1), *v = p->cr + (y >> 1) * (p->stride >> 1);
        int x = 0;
#ifdef NEON
        for (; x + 16 <= p->w; x += 16) {
            uint8x16_t yy = vld1q_u8(l + x); uint8x16x4_t o;
            int16x8_t cu = vreinterpretq_s16_u16(vshll_n_u8(veor_u8(vld1_u8(u + x / 2), vdup_n_u8(128)), 8)), cv = vreinterpretq_s16_u16(vshll_n_u8(veor_u8(vld1_u8(v + x / 2), vdup_n_u8(128)), 8));
            int16x8_t r = vqdmulhq_n_s16(cv, KRV), b = vqdmulhq_n_s16(cu, KBU), g = vaddq_s16(vqdmulhq_n_s16(cu, KGU), vqdmulhq_n_s16(cv, KGV));
            int16x8_t y0 = vreinterpretq_s16_u16(vsubl_u8(vget_low_u8(yy), vdup_n_u8(16))), y1 = vreinterpretq_s16_u16(vsubl_u8(vget_high_u8(yy), vdup_n_u8(16)));
            int16x8x2_t r2 = vzipq_s16(r, r), g2 = vzipq_s16(g, g), b2 = vzipq_s16(b, b);
            y0 = vqdmulhq_n_s16(vshlq_n_s16(y0, 7), KY); y1 = vqdmulhq_n_s16(vshlq_n_s16(y1, 7), KY);
            o.val[0] = vcombine_u8(vqrshrun_n_s16(vaddq_s16(y0, r2.val[0]), 5), vqrshrun_n_s16(vaddq_s16(y1, r2.val[1]), 5));
            o.val[1] = vcombine_u8(vqrshrun_n_s16(vsubq_s16(y0, g2.val[0]), 5), vqrshrun_n_s16(vsubq_s16(y1, g2.val[1]), 5));
            o.val[2] = vcombine_u8(vqrshrun_n_s16(vaddq_s16(y0, b2.val[0]), 5), vqrshrun_n_s16(vaddq_s16(y1, b2.val[1]), 5));
            o.val[3] = vdupq_n_u8(255);
            vst4q_u8(out + x * 4, o);
        }
#endif
        for (; x < p->w; x++) {
            int cu = (u[x >> 1] - 128) * 256, cv = (v[x >> 1] - 128) * 256, yy = ((l[x] - 16) * 128 * KY) >> 15;
            int r = (yy + (cv * KRV >> 15) + 16) >> 5, g = (yy - (cu * KGU >> 15) - (cv * KGV >> 15) + 16) >> 5, b = (yy + (cu * KBU >> 15) + 16) >> 5;
#define C8(v) ((v) < 0 ? 0 : (v) > 255 ? 255 : (v))
            out[x * 4] = C8(r); out[x * 4 + 1] = C8(g); out[x * 4 + 2] = C8(b); out[x * 4 + 3] = 255;
        }
    }
}
