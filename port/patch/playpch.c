@@sub
            *srcP = 32768 + *srcP++;
            *srcP = 32768 - *srcP;
            *srcP = 32768 + *++srcP;
==>
            srcP[0] = 32768 + srcP[0]; srcP[1] = 32768 - srcP[1]; srcP[2] = 32768 + srcP[2];
