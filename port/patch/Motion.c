@@sub 3
                    *srcP = 32768 + *srcP++;
                    *srcP = 32768 - *srcP;
                    *srcP = 32768 + *++srcP;
==>
                    srcP[0] = 32768 + srcP[0]; srcP[1] = 32768 - srcP[1]; srcP[2] = 32768 + srcP[2];
@@sub
    if (ewP->mnwP[ewP->mtn_no].datP != NULL)
    {
==>
    if (ewP->mnwP[ewP->mtn_no].datP != NULL)
    {
        /* a change of motion may start one past the last frame, where the last joint's angles are pointers; it wraps to the first after this tick */
        if (add > 0 && !((mode & 0x1) && ewP->frm_mode != 0) && ewP->frm_no == (int)(ewP->mnwP[ewP->mtn_no].frm_num << 16)) ewP->frm_no = 0;
