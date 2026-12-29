/* PS2 types used by the game's headers. Hardware interfaces (GS, VIF, DMA, IOP) are not declared. */
#ifndef CVX_SCE_HOST_H
#define CVX_SCE_HOST_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

typedef unsigned char u_char;
typedef unsigned short u_short;
typedef unsigned int u_int;
#define u_long cvx_u64                  /* the C library has a 32-bit one */
typedef uint64_t u_long;                /* 64 bits on the console */
typedef struct { uint64_t lo, hi; } __attribute__((aligned(16))) u_long128;

/* cri_xpts.h makes these from the EE's long (64 bits) and 128-bit modes; this comes first (-include) and wins. */
#define _TYPEDEF_Uint64
typedef uint64_t Uint64;
#define _TYPEDEF_Sint64
typedef int64_t Sint64;
#define _TYPEDEF_Uint128
typedef u_long128 Uint128;
#define _TYPEDEF_Sint128
typedef u_long128 Sint128;

typedef float sceVu0FVECTOR[4] __attribute__((aligned(16)));
typedef float sceVu0FMATRIX[4][4] __attribute__((aligned(16)));
typedef int sceVu0IVECTOR[4] __attribute__((aligned(16)));

/* The two register images inside a TIM2 picture header: the bits' places are the file format's. */
typedef struct {
    uint64_t TBP0 : 14, TBW : 6, PSM : 6, TW : 4, TH : 4, TCC : 1, TFX : 2, CBP : 14, CPSM : 4, CSM : 1, CSA : 5, CLD : 3;
} sceGsTex0;
typedef struct {
    uint64_t LCM : 1, pad01 : 1, MXL : 3, MMAG : 1, MMIN : 3, MTBA : 1, pad10 : 9, L : 2, pad21 : 11, K : 12, pad44 : 20;
} sceGsTex1;
_Static_assert(sizeof(sceGsTex0) == 8 && sizeof(sceGsTex1) == 8, "TIM2 register images");

/* the console's primitive types; the drawing code names them */
enum { SCE_GS_PRIM_POINT, SCE_GS_PRIM_LINE, SCE_GS_PRIM_LINESTRIP, SCE_GS_PRIM_TRI, SCE_GS_PRIM_TRISTRIP, SCE_GS_PRIM_TRIFAN, SCE_GS_PRIM_SPRITE };
typedef u_long128 long128;
#define SCE_GS_SET_PRIM(prim, iip, tme, fge, abe, aa1, fst, ctxt, fix) ((u_long)(prim) | (u_long)(iip) << 3 | (u_long)(tme) << 4 | \
    (u_long)(fge) << 5 | (u_long)(abe) << 6 | (u_long)(aa1) << 7 | (u_long)(fst) << 8 | (u_long)(ctxt) << 9 | (u_long)(fix) << 10)
#define SCE_GIF_SET_TAG(nloop, eop, pre, prim, flg, nreg) ((u_long)(nloop) | (u_long)(eop) << 15 | (u_long)(pre) << 46 | \
    (u_long)(prim) << 47 | (u_long)(flg) << 58 | (u_long)(nreg) << 60)

/* random numbers of 31 bits, as the console's library gives and the game's macros expect; ours, so runs repeat */
int cvx_rand(void);
void cvx_srand(unsigned seed);
#define rand cvx_rand
#define srand cvx_srand

/* vectors of four, the last often left alone (game/math.c) */
void sceVu0SubVector(float *r, const float *a, const float *b);
void sceVu0AddVector(float *r, const float *a, const float *b);
void sceVu0OuterProduct(float *r, const float *a, const float *b);
void sceVu0Normalize(float *r, const float *a);
void sceVu0ScaleVector(float *r, const float *a, float k);
void sceVu0ITOF12Vector(float *r, int *a);
void sceVu0FTOI0Vector(int *r, const float *a);
float sceVu0InnerProduct(const float *a, const float *b);

/* a memory card's directory entry (sys/memcard.c) */
typedef struct { u_char Create[8], Modify[8]; u_int FileSizeByte; u_short AttrFile, Reserve1; u_int Reserve2, PdaAplNo; char EntryName[32]; } sceMcTblGetDir;

/* the disc library (sys/files.c) */
typedef struct { u_char trycount, spindlctrl, datapattern, pad; } sceCdRMode;
typedef struct { u_char stat, second, minute, hour, pad, day, month, year; } sceCdCLOCK;
enum { SCECdEXIT = 5, scePadDmaBufferMax = 16, scePadStateFindCTP1 = 2, scePadStateStable = 6, InfoModeCurID = 1, InfoModeCurExID = 2 };

/* Named by the shared headers only; nothing in the port looks inside. */
typedef struct { uint32_t lsn, size; char name[16]; u_char date[8]; uint32_t flag; } sceCdlFILE;
typedef struct { int unused; } sceGsDBuffDc, sceIpuDmaEnv, sceMpeg, sceMpegCbData, sceMpegCbDataStr, sceMpegCbDataTimeStamp,
    sceMpegCbDataError, sceSifClientData;

#endif
