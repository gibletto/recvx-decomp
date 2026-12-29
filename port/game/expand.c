/* Expand(): LZ decompression. Replaces the EE assembly in expand.c.
   Based on the C version by Clownacy in recvx-decomp. */
#include "../../include/ps2/veronica/prog/expand.h"

EXPAND_CTRL_BUF ExpandCtrlBuf;

void Init_Expand() { ExpandCtrlBuf.flag.abort = 0; }

typedef struct { const unsigned char *s; unsigned bits, left; } Bits;

static inline unsigned bit(Bits *b)
{
    unsigned r;
    if (!b->left) { b->bits = *b->s++; b->left = 8; }
    r = b->bits & 1;
    b->bits >>= 1; b->left--;
    return r;
}

int Expand(char *src, unsigned char *d)
{
    unsigned char *top = d;
    Bits b = { (const unsigned char *)src, 0, 0 };
    for (;;) {
        const unsigned char *from;
        unsigned n;
        if (bit(&b)) { *d++ = *b.s++; continue; }
        if (!bit(&b)) {
            n = bit(&b) << 1;
            n = (n | bit(&b)) + 2;
            from = d - 0x100 + *b.s++;
        } else {
            unsigned w = b.s[0] | b.s[1] << 8;
            b.s += 2;
            if (!w) return (int)(d - top);
            from = d - 0x2000 + (w >> 3);
            n = w & 7 ? (w & 7) + 2 : *b.s++ + 1u;
        }
        while (n--) *d++ = *from++;     /* one by one: it may overlap itself */
    }
}
