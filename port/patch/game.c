@@top
extern int cvx_passes(void); extern void cvx_between(void); extern void cvx_done(void);
@@sub
        if (i == (sys->loop_ct - 1)) 
==>
        { extern void host_mark(int); host_mark(0); }
        for (int pass = cvx_passes(); pass > 0; --pass ? cvx_between() : cvx_done())
        if (i == (sys->loop_ct - 1)) 
@@sub
        if (((sys->st_flg & 0x200000)) && (!(sys->cb_flg & 0x1)))
==>
        { extern void host_mark(int); host_mark(1); }
        if (((sys->st_flg & 0x200000)) && (!(sys->cb_flg & 0x1)))
@@sub
    njControl3D(0x2500);
    njSetCheapShadowMode(0x80);
==>
    { extern void cvx_room(int); cvx_room(1); }
    njControl3D(0x2500);
    njSetCheapShadowMode(0x80);
@@sub
    njControl3D(0x2400);
    if ((sys->en_objn != 0) && (sys->pt_flg & 2)) {
==>
    { extern void cvx_room(int); cvx_room(0); }
    njControl3D(0x2400);
    if ((sys->en_objn != 0) && (sys->pt_flg & 2)) {
@@sub
                bhAllDrawModel();
==>
                { extern void cvx_bars(void); cvx_bars(); }
                bhAllDrawModel();
