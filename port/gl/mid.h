/* 60 fps interpolation (mid.c) */
int cvx_mid_ready(unsigned swaps);
void cvx_mid_begin(void), cvx_mid_end(void), cvx_mid_keep(unsigned swaps);
extern int cvx_mid_mute;
