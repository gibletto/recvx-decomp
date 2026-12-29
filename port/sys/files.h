/* Disc file access and read-ahead thread. */
#ifndef CVX_FILES_H
#define CVX_FILES_H
#include "../disc/disc.h"
void files_open(void);
int files_find(const char *name, DiscFile *f);
int files_read(const DiscFile *f, uint32_t off, uint32_t n, void *to);  /* any thread; bytes past the end are 0 */
int files_afs(int part, int id, DiscFile *f);
void files_pump(void);                                                  /* without the thread: do its work now */
void files_kick(void);
#endif
