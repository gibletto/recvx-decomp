@@top
#include "vec.h"
@@sub
    np.mxp[128][2] = np.mxp[128][1];
==>
    np.bp2 = np.buff2;
@@sub
np.vlp2[i] = (int*)np.mxp[128][2];
==>
np.vlp2[i] = (int*)np.bp2;
@@sub
np.mxp[128][2] = (NJS_MATRIX*)((int)np.mxp[128][2] + ulSize);
==>
np.bp2 += ulSize;
@@sub
    fp = (NJS_POINT4*)((int)fp | 0x30000000);
==>

@@sub 2
pHdr1 = (HDR_PS*)((int)pHdr1 | 0x30000000);
==>

@@asm npTransform 1
    for (int k = 0; k < 3; k++) {
        (&fp[0].x)[k] = (&sp[0].x)[k] + ((&dp[0].x)[k] - (&sp[0].x)[k]) * no;
        (&fp[1].x)[k] = (&sp[1].x)[k] + ((&dp[1].x)[k] - (&sp[1].x)[k]) * no;
    }
@@asm npTransform 2
    fp[0] = sp[0]; fp[1] = sp[1];
@@asm npSetOffsetUV 1
{
        do {
            int n = *plp++; if (n < 0) n = -n;
            do { plp[1] += offu; plp[2] += offv; plp += 3; } while (--n > 0);
            plp += usr_num;
        } while (--srp_num > 0);
}
@@asm npSetOffsetUV2 1
{
        do {
            int n = *plp++; if (n < 0) n = -n;
            do { plp[1] += offu; plp[2] += offv; plp += 3; } while (--n > 0);
            plp += usr_num;
        } while (--srp_num > 0);
}
@@asm npInitCalcSkin 1
            float *d = (float *)np.mxp[i][0]; BH_PWORK *pw = pwp;
            memcpy(d, &owp->mtx, 64); d[12] -= pw->px; d[13] -= pw->py; d[14] -= pw->pz;
            memcpy(d + 16, d, 64);
@@asm npCalcSkin 1
            float *a = (float *)np.mxp[rg0][0], *b = (float *)np.mxp[rg0][1];
            cvx_xf2(a, b, lv, &p0->x, p1);
@@asm npCalcSkin 2
            float *a = (float *)np.mxp[rg0][0], *b = (float *)np.mxp[rg0][1];
            cvx_xn2(a, b, lv, &p0->x, p1);
@@asm npCalcSkin 3
            float *b = (float *)np.mxp[rg0][1];
            cvx_xf(b, &p0->x, p1); cvx_xn(b, &p0[1].x, p1 + 4);
@@asm npInitCalcSkinFM 1
            float *d = (float *)np.mxp[i][0]; BH_PWORK *pw = pwp;
            memcpy(d, &owp->mtx, 64); d[12] -= pw->px; d[13] -= pw->py; d[14] -= pw->pz;
            memcpy(d + 16, d, 64);
@@asm npCalcSkinFM 1
            float *a = (float *)np.mxp[rg0][0], *b = (float *)np.mxp[rg0][1];
            cvx_xf2(a, b, lv, &p0->x, p1);
@@asm npCalcSkinFM 2
            float *a = (float *)np.mxp[rg0][0], *b = (float *)np.mxp[rg0][1];
            cvx_xn2(a, b, lv, &p0->x, p1);
@@asm npCalcSkinFM 3
            float *b = (float *)np.mxp[rg0][1];
            cvx_xf(b, &p0->x, p1); cvx_xn(b, &p0[1].x, p1 + 4);
