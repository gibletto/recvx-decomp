@@sub
    sys->ts_flg |= 0x180;
}
==>
    sys->ts_flg |= 0x180;
    { extern void cvx_ready(void); cvx_ready(); }
}
