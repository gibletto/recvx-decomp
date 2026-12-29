@@top
#include "../gl/prim.h"
@@re 2
(addr\[(?:no|cont_no)\])\.count = 1;
==>
\1.count = 1; cvx_tex_touch(&\1);
@@sub
StoreRenderTex(((NJS_TEXMEMLIST*)Ps2_current_texlist->textures[Ps2_current_texno].texaddr)->texinfo.texsurface.pSurface);
==>
cvx_capture((NJS_TEXMEMLIST*)Ps2_current_texlist->textures[Ps2_current_texno].texaddr);
@@sub
StoreRenderTex(Ps2_tex_info[no].texinfo.texsurface.pSurface);
==>
cvx_capture(&Ps2_tex_info[no]);
@@sub
char* index(char*, int);
==>
char* index(const char*, int);
