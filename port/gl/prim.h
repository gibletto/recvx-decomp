#ifndef CVX_PRIM_H
#define CVX_PRIM_H
#include "rd.h"
extern int cvx_tex, cvx_blend, cvx_clamp;
RDKey cvx_key(u_long prim, int *sorted, int solid);
int cvx_bin(float z);
void cvx_state_dirty(void);
void cvx_tex_touch(NJS_TEXMEMLIST *t);
void cvx_capture(NJS_TEXMEMLIST *t);
#endif
