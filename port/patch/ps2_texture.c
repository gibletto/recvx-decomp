@@top
#include "../gl/prim.h"
@@sub
addr[no].count = 1;
==>
addr[no].count = 1; cvx_tex_touch(&addr[no]);
@@re 1
palnum = \*\(\(int\*\)ap\)\+\+;
==>
palnum = *(int*)ap; ap = (void*)((int*)ap + 1);
