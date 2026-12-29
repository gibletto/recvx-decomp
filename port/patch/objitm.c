@@asm bhObj005 1
    /* every second vertex gets a new normal and the one after it a new height; the other half next frame */
    int half = nb >> 1, row = sys->wt_zp;
    float *c = (float *)pCnk, *o = (float *)pOrg;
    if (j == 0) { o[1] = c[1] + **(float **)c; c += 8; o += 8; half--; }
    for (; half > 0; half--, c += 16, o += 16) {
        float *h = *(float **)c;
        float dx = h[row] - h[-row], dz = h[1] - h[-1], q = 1.0f / (fabsf(dx) + 2.0f + fabsf(dz));
        o[4] = -dx * q; o[5] = -2.0f * q; o[6] = -dz * q;
        o[9] = c[9] + **(float **)(c + 8);
    }
@@asm bhObj005 2
    float *h = (float *)sys->wt_wvp;
    for (int k = sys->wt_nbpt & ~3; k > 0; k--, h++) { *h -= 0.2f; if (*h < 0) *h = 0; }
