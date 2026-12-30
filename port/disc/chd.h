/* CHD images (chdman's createdvd and createcd), through libchdr. Not safe for two threads at once. */
#ifndef CVX_CHD_H
#define CVX_CHD_H
#include <stdint.h>
#include <stdio.h>

typedef struct Chd Chd;

/* NULL if f is no CHD. NULL with *why set if it is one that can't be used. f stays the caller's, and open until chd_done. */
Chd *chd_from(FILE *f, const char **why);
void chd_done(Chd *c);
/* Where data track number n (from 0) of a CD begins. 0 when there is none. */
int chd_track(Chd *c, int n, int64_t *start);
/* Unpacked bytes. 1 when all were read. */
int chd_bytes(Chd *c, uint64_t at, uint32_t n, void *to);
/* Reads the packed form of these bytes and drops it. 0 when this kind of CHD can't say where that is. */
int chd_warm(Chd *c, uint64_t at, uint64_t n);
#endif
