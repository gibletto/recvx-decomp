#define _FILE_OFFSET_BITS 64
#include "chd.h"
#include <stdlib.h>
#include <string.h>
#include "libchdr/include/libchdr/chd.h"

/* A CHD is cut into hunks (4 KB, or 8 CD sectors), each packed for itself. The game reads several files a little at a time, so the hunks
   used last are kept. */
#define KEEP 16
#define KEEP_BYTES (1024 * 1024)

struct Chd {
    chd_file *chd;
    const chd_header *h;
    FILE *f;
    uint8_t *mem, *scrap;
    uint32_t hunk[KEEP], used[KEEP], tick;      /* hunk: its number + 1, 0 for none */
    int keep;
};

enum { SELF = 5 };      /* the map's types: 0 to 3 packed, 4 as it is, 5 the same as an earlier hunk */

static uint32_t be(const uint8_t *p, int n) { uint32_t v = 0; while (n--) v = v << 8 | *p++; return v; }

/* A hunk that is a copy names the first one: a damaged map could run in circles, or to a parent */
static int map_ok(const chd_header *h)
{
    if (h->version < 5 || h->compression[0] == CHD_CODEC_NONE) return 1;
    for (uint32_t i = 0; i < h->totalhunks; i++) {
        const uint8_t *m = h->rawmap + (size_t)i * 12;
        if (m[0] > SELF || (m[0] < 4 && !h->compression[m[0]]) || (m[0] == SELF && (be(m + 4, 2) || be(m + 6, 4) >= i))) return 0;
    }
    return 1;
}

Chd *chd_from(FILE *f, const char **why)
{
    char magic[8];
    Chd *c;
    chd_error e;
    if (fseek(f, 0, SEEK_SET) || fread(magic, 8, 1, f) != 1 || memcmp(magic, "MComprHD", 8)) return NULL;
    if (!(c = calloc(1, sizeof *c))) { *why = "out of memory"; return NULL; }
    e = chd_open_file(f, CHD_OPEN_READ, NULL, &c->chd);
    if (e == CHDERR_NONE) {
        c->f = f; c->h = chd_get_header(c->chd);
        c->keep = KEEP_BYTES / c->h->hunkbytes;
        if (c->keep > KEEP) c->keep = KEEP;
        if (c->keep < 2) c->keep = 2;
        if (!map_ok(c->h)) e = CHDERR_INVALID_DATA;
        else if (!(c->mem = malloc((size_t)c->keep * c->h->hunkbytes)) || !(c->scrap = malloc(65536))) e = CHDERR_OUT_OF_MEMORY;
    } else c->chd = NULL;
    if (e == CHDERR_NONE) return c;
    *why = e == CHDERR_REQUIRES_PARENT ? "this CHD holds only the differences from another one (its parent); use a CHD made without a parent"
         : e == CHDERR_OUT_OF_MEMORY ? "out of memory"
         : e == CHDERR_UNSUPPORTED_VERSION || e == CHDERR_UNSUPPORTED_FORMAT ? "this kind of CHD isn't supported; chdman's createdvd makes one that is"
         : "the CHD is damaged or incomplete";
    chd_done(c);
    return NULL;
}

void chd_done(Chd *c)
{
    if (!c) return;
    if (c->chd) chd_close(c->chd);
    free(c->mem); free(c->scrap);
    free(c);
}

int chd_track(Chd *c, int n, int64_t *start)
{
    static const uint32_t tags[] = { CDROM_TRACK_METADATA2_TAG, CDROM_TRACK_METADATA_TAG, GDROM_TRACK_METADATA_TAG };
    int64_t at = 0;
    for (int i = 0; i < 99; i++) {
        char s[256], type[32] = "", pgtype[32] = "", *p;
        int frames = 0, pregap = 0;
        uint32_t got = 0;
        chd_error e = CHDERR_METADATA_NOT_FOUND;
        for (int k = 0; k < 3 && e; k++) e = chd_get_metadata(c->chd, tags[k], i, s, sizeof s - 1, &got, NULL, NULL);
        if (e) return 0;
        s[got < sizeof s ? got : sizeof s - 1] = 0;
        if ((p = strstr(s, "TYPE:"))) sscanf(p, "TYPE:%31s", type);
        if ((p = strstr(s, "FRAMES:"))) sscanf(p, "FRAMES:%d", &frames);
        if ((p = strstr(s, "PREGAP:"))) sscanf(p, "PREGAP:%d", &pregap);
        if ((p = strstr(s, "PGTYPE:"))) sscanf(p, "PGTYPE:%31s", pgtype);
        if (frames < 0 || pregap < 0) return 0;
        if (strcmp(type, "AUDIO") && !n--) { *start = (at + (*pgtype == 'V' ? pregap : 0)) * c->h->unitbytes; return 1; }
        at += (frames + 3) / 4 * 4;             /* chdman fills each track up to four */
    }
    return 0;
}

static const uint8_t *hunk(Chd *c, uint32_t n, int only)
{
    int at = 0;
    for (int i = 0; i < c->keep; i++) {
        if (c->hunk[i] == n + 1) { c->used[i] = ++c->tick; return c->mem + (size_t)i * c->h->hunkbytes; }
        if (c->used[i] < c->used[at]) at = i;
    }
    if (only) return NULL;
    uint8_t *m = c->mem + (size_t)at * c->h->hunkbytes;
    c->hunk[at] = 0; c->used[at] = 0;
    if (chd_read(c->chd, n, m) != CHDERR_NONE) return NULL;
    c->hunk[at] = n + 1; c->used[at] = ++c->tick;
    return m;
}

int chd_bytes(Chd *c, uint64_t at, uint32_t n, void *to)
{
    uint8_t *out = to;
    const uint32_t size = c->h->hunkbytes;
    if (at > c->h->logicalbytes || n > c->h->logicalbytes - at) return 0;
    while (n) {
        uint32_t no = at / size, in = at % size, k = size - in < n ? size - in : n;
        const uint8_t *m = hunk(c, no, k == size && !((uintptr_t)out & 7));
        if (m) memcpy(out, m + in, k);
        else if (k < size || ((uintptr_t)out & 7) || chd_read(c->chd, no, out) != CHDERR_NONE) return 0;      /* a whole one goes straight there */
        at += k; out += k; n -= k;
    }
    return 1;
}

int chd_warm(Chd *c, uint64_t at, uint64_t n)
{
    const uint32_t size = c->h->hunkbytes;
    if (c->h->version < 5 || c->h->compression[0] == CHD_CODEC_NONE) return 0;
    for (uint64_t i = at / size; n && i <= (at + n - 1) / size && i < c->h->totalhunks; i++) {
        const uint8_t *m = c->h->rawmap + i * 12;
        uint32_t len = be(m + 1, 3);
        if (m[0] == SELF) continue;
#ifdef _WIN32
        if (_fseeki64(c->f, (int64_t)be(m + 4, 2) << 32 | be(m + 6, 4), SEEK_SET)) break;
#else
        if (fseeko(c->f, (int64_t)be(m + 4, 2) << 32 | be(m + 6, 4), SEEK_SET)) break;
#endif
        while (len) { uint32_t k = len < 65536 ? len : 65536; if (fread(c->scrap, 1, k, c->f) != k) return 1; len -= k; }
    }
    return 1;
}
