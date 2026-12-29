@@top
#include "vec.h"
@@sub
*nlist++ = (int)&dvp[*nlist * vofs];
==>
*nlist = (int)&dvp[*nlist * vofs]; nlist++;
@@sub
    for (i = ((((unsigned int)(fm->tangsrc->vlist[1] >> 16) * fm->vofs) + 128) * 4) >> 2; i > 0; i--)
==>
    /* a quadword a step: the original counted words here and wrote four times the buffer */
    for (i = ((((unsigned int)(fm->tangsrc->vlist[1] >> 16) * fm->vofs) + 128) * 4) >> 4; i > 0; i--)
@@func _fmCnkCalcMuscle
void _fmCnkCalcMuscle(MASK_WORK* fm)
{
    float *dvp = (float*)&fm->dst->vlist[fm->vtop], *svp = (float*)&fm->src->vlist[fm->vtop];
    TANG_WORK *jaw = fm->jaw; LIST_WORK *con = fm->list; VLIST_WORK *list = fm->vlist;
    float *param = (float*)&fm->param;
    int n, i;
    for (n = fm->jnum; n > 0; n--, jaw++) memcpy(&dvp[jaw->id * 8], &svp[jaw->id * 8], 32);
    for (n = fm->lnum; n > 0; n--, list++) {
        float sum = 0, x = 0, y = 0, z = 0, *d = &dvp[list->id * 8], *s = &svp[list->id * 8];
        for (i = list->mnum; i > 0; i--, con++) {
            float para = param[con->id], rate;
            if (para == 0) continue;
            rate = con->scal * fabsf(para); sum += rate; rate *= para;
            x += con->vec.x * rate; y += con->vec.y * rate; z += con->vec.z * rate;
        }
        memcpy(d, s, 16);
        if (sum != 0) { sum = 1.0f / sum; d[0] += x * sum; d[1] += y * sum; d[2] += z * sum; }
    }
}
@@asm _fmCnkCalcJaw 1
    cvx_xf((float *)mat, &dvp1->x, &vec.x); vec.w = dvp1->w;
@@asm _fmCnkCalcJaw 2
    njTranslate(mat2, jawtrans, 0, 0);
    njMultiMatrix(mat2, jmat1);
    cvx_xf((float *)mat2, &dvp1->x, &vec.x); vec.w = dvp1->w;
@@asm _fmCnkCalcEye 1
    float p[3];
    cvx_xf((float *)&fm->eyemat[i], (float *)obj->pos, p);
    cvx_xf((float *)&fm->eyemat[i], &t3.x, &q3.x);
    r3 = *(NJS_POINT3 *)&fm->param.eye;
@@asm _fmCnkCalcTang 1
    njUnitMatrix(mat);
@@asm _fmCnkCalcTang 2
    float *m = (float *)mat; m[8] *= tangz; m[9] *= tangz; m[10] *= tangz;
    cvx_xf(m, &svp[calc_ofs], &dvp[calc_ofs]);
