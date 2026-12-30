/* Reads ISO, BIN/CUE and CHD disc images. */
#ifndef CVX_DISC_H
#define CVX_DISC_H
#include <stdint.h>

#define DISC_SECTOR 2048

typedef struct Disc Disc;
typedef struct { uint32_t lsn, size; } DiscFile;

/* Opens an .iso, .bin, .cue or .chd. NULL if it can't be read; why (may be NULL) then points at a reason. */
Disc *disc_open(const char *path, const char **why);
void disc_close(Disc *d);
/* Whole sectors of user data. 1 when all were read. */
int disc_read(Disc *d, uint32_t lsn, uint32_t count, void *to);
/* Part of a file, by bytes. 1 when all was read. */
int disc_read_at(Disc *d, const DiscFile *f, uint32_t offset, uint32_t bytes, void *to);
/* A compressed image (CHD): reads part of a file into Linux's memory as it is on the card, without unpacking it. 0 for other images. */
int disc_warm(Disc *d, const DiscFile *f, uint32_t offset, uint32_t bytes);
int disc_packed(const Disc *d);
/* Finds "DIR\\NAME.EXT" or "DIR/NAME.EXT" whatever its case, with or without ";1". 1 when found. */
int disc_find(Disc *d, const char *path, DiscFile *out);
/* Calls each for every file. */
void disc_list(Disc *d, void (*each)(const char *path, const DiscFile *f, void *arg), void *arg);
#endif
