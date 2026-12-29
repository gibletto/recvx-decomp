@@re 1
(    attr = bhCheckCutAttribute\(cam\.plx, cam\.plz, plp->flr_no\);\r?\n    cam\.attr = attr;)
==>
#ifdef CVX_RECORD
    { extern void tour_camera(void); tour_camera(); }   /* tools/vis */
#endif
\1
