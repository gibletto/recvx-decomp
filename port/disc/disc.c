#define _FILE_OFFSET_BITS 64
#include "disc.h"
#include "chd.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define seek_to(f, o) _fseeki64(f, o, SEEK_SET)
#else
#define seek_to(f, o) fseeko(f, o, SEEK_SET)
#endif

#define RUN 32      /* raw sectors read at once */

struct Disc {
    FILE *f;
    Chd *chd;                   /* f is a CHD: stride, skip and start count in what it holds */
    uint32_t stride, skip;      /* bytes from one sector to the next, and to its user data */
    int64_t start;              /* the first sector's place in the file */
    uint32_t root_lsn, root_size;
    uint8_t *raw;
};

static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

int disc_read(Disc *d, uint32_t lsn, uint32_t count, void *to)
{
    uint8_t *out = to;
    if (d->chd) {
        uint64_t at = d->start + (uint64_t)lsn * d->stride + d->skip;
        if (d->stride == DISC_SECTOR) return chd_bytes(d->chd, at, count * DISC_SECTOR, out);
        for (; count; count--, at += d->stride, out += DISC_SECTOR) if (!chd_bytes(d->chd, at, DISC_SECTOR, out)) return 0;
        return 1;
    }
    if (seek_to(d->f, d->start + (int64_t)lsn * d->stride)) return 0;
    if (d->stride == DISC_SECTOR) return fread(out, DISC_SECTOR, count, d->f) == count;
    while (count) {
        uint32_t n = count < RUN ? count : RUN;
        if (fread(d->raw, d->stride, n, d->f) != n) return 0;
        for (uint32_t i = 0; i < n; i++, out += DISC_SECTOR) memcpy(out, d->raw + i * d->stride + d->skip, DISC_SECTOR);
        count -= n;
    }
    return 1;
}

int disc_read_at(Disc *d, const DiscFile *f, uint32_t offset, uint32_t bytes, void *to)
{
    uint8_t part[DISC_SECTOR], *out = to;
    if (offset > f->size || bytes > f->size - offset) return 0;
    while (bytes) {
        uint32_t lsn = f->lsn + offset / DISC_SECTOR, in = offset % DISC_SECTOR, n;
        if (!in && bytes >= DISC_SECTOR) {
            n = bytes / DISC_SECTOR;
            if (!disc_read(d, lsn, n, out)) return 0;
            n *= DISC_SECTOR;
        } else {
            n = DISC_SECTOR - in < bytes ? DISC_SECTOR - in : bytes;
            if (!disc_read(d, lsn, 1, part)) return 0;
            memcpy(out, part + in, n);
        }
        out += n; offset += n; bytes -= n;
    }
    return 1;
}

int disc_warm(Disc *d, const DiscFile *f, uint32_t offset, uint32_t bytes)
{
    if (!d->chd || offset >= f->size) return 0;
    if (bytes > f->size - offset) bytes = f->size - offset;
    return chd_warm(d->chd, d->start + (uint64_t)f->lsn * d->stride + (uint64_t)offset * d->stride / DISC_SECTOR, (uint64_t)bytes * d->stride / DISC_SECTOR);
}

int disc_packed(const Disc *d) { return d->chd != NULL; }

/* The volume descriptor is sector 16; which layout puts "CD001" there tells what the file is. */
static int probe(Disc *d)
{
    static const struct { uint32_t stride, skip; } kinds[] = { { 2048, 0 }, { 2352, 24 }, { 2352, 16 }, { 2336, 8 }, { 2448, 24 }, { 2448, 16 },
        { 2448, 0 }, { 2448, 8 } /* CHD only, from here */ };
    uint8_t pvd[DISC_SECTOR];
    for (unsigned i = 0; i < sizeof kinds / sizeof *kinds - (d->chd ? 0 : 2); i++) {
        d->stride = kinds[i].stride; d->skip = kinds[i].skip;
        if (disc_read(d, 16, 1, pvd) && pvd[0] == 1 && !memcmp(pvd + 1, "CD001", 5)) {
            d->root_lsn = le32(pvd + 156 + 2);
            d->root_size = le32(pvd + 156 + 10);
            return 1;
        }
    }
    return 0;
}

static int ends_with(const char *s, const char *end)
{
    size_t n = strlen(s), m = strlen(end);
    if (n < m) return 0;
    for (s += n - m; *end; s++, end++) if (tolower((unsigned char)*s) != *end) return 0;
    return 1;
}

/* The CUE's first data track: its file, beside the CUE, and its INDEX 01 there. */
static int read_cue(const char *path, char *bin, size_t room, uint32_t *index)
{
    char line[1024], name[512] = "", *a, *b;
    int data = 0, found = 0;
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    while (!found && fgets(line, sizeof line, f)) {
        unsigned m, s, fr;
        for (a = line; isspace((unsigned char)*a) || (unsigned char)*a >= 0x80; a++) ;      /* a byte order mark too */
        if (!strncmp(a, "FILE", 4)) {
            for (a += 4; *a == ' ' || *a == '\t'; a++) ;
            b = *a == '"' ? strchr(++a, '"') : a + strcspn(a, " \t\r\n");
            if (b) { *b = 0; snprintf(name, sizeof name, "%s", a); }
        } else if (!strncmp(a, "TRACK", 5)) data = strstr(a, "MODE") != NULL;
        else if (data && sscanf(a, "INDEX 01 %u:%u:%u", &m, &s, &fr) == 3) { *index = (m * 60 + s) * 75 + fr; found = 1; }
    }
    fclose(f);
    if (!found || !*name) return 0;
    a = strrchr(path, '/'); b = strrchr(path, '\\');
    if (!a || (b && b > a)) a = b;
    if (strchr(name, '/') || strchr(name, '\\') || strchr(name, ':')) {     /* a path of the machine that made it: its name only */
        char *n1 = strrchr(name, '/'), *n2 = strrchr(name, '\\');
        if (!n1 || (n2 && n2 > n1)) n1 = n2;
        if (n1) memmove(name, n1 + 1, strlen(n1 + 1) + 1);
    }
    return snprintf(bin, room, "%.*s%s", a ? (int)(a + 1 - path) : 0, path, name) < (int)room;
}

/* Renamed dumps leave the CUE naming a file that is gone ("mycd.bin"): then the image with the CUE's own name. */
static FILE *open_beside(const char *cue, char *bin, size_t room)
{
    static const char *const ends[] = { "bin", "BIN", "iso", "ISO", "img", "IMG" };
    size_t n = strlen(cue) - 3;
    FILE *f = NULL;
    if (n + 4 > room) return NULL;
    memcpy(bin, cue, n);
    for (int i = 0; !f && i < 6; i++) { strcpy(bin + n, ends[i]); f = fopen(bin, "rb"); }
    return f;
}

Disc *disc_open(const char *path, const char **why)
{
    char bin[1024];
    const char *no = NULL;
    uint32_t index = 0;
    Disc *d = calloc(1, sizeof *d);
    if (!d || !(d->raw = malloc(RUN * 2448))) no = "out of memory";
    else if (ends_with(path, ".cue")) {
        if (!read_cue(path, bin, sizeof bin, &index)) no = "the CUE names no data track";
        else if (!(d->f = fopen(bin, "rb")) && !(d->f = open_beside(path, bin, sizeof bin))) no = "the CUE's image isn't beside it";
    } else if (!(d->f = fopen(path, "rb"))) no = "the image can't be opened";
    if (!no) d->chd = chd_from(d->f, &no);
    if (d->chd) {
        no = "no ISO 9660 disc in the CHD";
        for (int i = 0; no && (i ? chd_track(d->chd, i - 1, &d->start) : 1); i++) if (probe(d)) no = NULL;
    } else if (!no && !probe(d)) {
        /* a track that doesn't begin the file */
        static const uint32_t strides[] = { 2352, 2048, 2336, 2448 };
        no = "no ISO 9660 disc in the image";
        for (int i = 0; index && no && i < 4; i++) {
            d->start = (int64_t)index * strides[i];
            if (probe(d) && d->stride == strides[i]) no = NULL;
        }
    }
    if (why) *why = no;
    if (no) { disc_close(d); return NULL; }
    return d;
}

void disc_close(Disc *d)
{
    if (!d) return;
    chd_done(d->chd);
    if (d->f) fclose(d->f);
    free(d->raw);
    free(d);
}

typedef int Visit(const char *name, int len, int is_dir, const DiscFile *f, void *arg);

static int walk(Disc *d, uint32_t lsn, uint32_t size, Visit *visit, void *arg)
{
    uint8_t s[DISC_SECTOR];
    for (uint32_t at = 0; at < size; at += DISC_SECTOR) {
        if (!disc_read(d, lsn + at / DISC_SECTOR, 1, s)) return 0;
        for (uint32_t i = 0; i + 33 < DISC_SECTOR && s[i]; i += s[i]) {
            const uint8_t *r = s + i;
            int len = r[32];
            DiscFile f = { le32(r + 2), le32(r + 10) };
            if (i + r[0] > DISC_SECTOR || 33 + len > r[0]) break;
            if (len == 1 && r[33] < 2) continue;                /* . and .. */
            for (int k = 0; k < len; k++) if (r[33 + k] == ';') len = k;
            if (visit((const char *)r + 33, len, r[25] & 2, &f, arg)) return 1;
        }
    }
    return 0;
}

typedef struct { const char *want; int len, dir; DiscFile f; } Find;

static int match(const char *name, int len, int is_dir, const DiscFile *f, void *arg)
{
    Find *q = arg;
    if (len != q->len || !is_dir != !q->dir) return 0;
    for (int i = 0; i < len; i++) if (toupper((unsigned char)name[i]) != toupper((unsigned char)q->want[i])) return 0;
    q->f = *f;
    return 1;
}

int disc_find(Disc *d, const char *path, DiscFile *out)
{
    DiscFile at = { d->root_lsn, d->root_size };
    for (;;) {
        Find q;
        while (*path == '/' || *path == '\\') path++;
        q.want = path; q.len = (int)strcspn(path, "/\\;");
        path += q.len;
        q.dir = *path == '/' || *path == '\\';
        if (!walk(d, at.lsn, at.size, match, &q)) return 0;
        at = q.f;
        if (!q.dir) { *out = at; return 1; }
    }
}

typedef struct { Disc *d; char path[256]; int depth; void (*each)(const char *, const DiscFile *, void *); void *arg; } List;

static int list_one(const char *name, int len, int is_dir, const DiscFile *f, void *arg)
{
    List *l = arg;
    size_t n = strlen(l->path);
    if (n + len + 2 > sizeof l->path) return 0;
    memcpy(l->path + n, name, len); l->path[n + len] = 0;
    if (!is_dir) l->each(l->path, f, l->arg);
    else if (l->depth < 8) { strcat(l->path, "/"); l->depth++; walk(l->d, f->lsn, f->size, list_one, l); l->depth--; }
    l->path[n] = 0;
    return 0;
}

void disc_list(Disc *d, void (*each)(const char *path, const DiscFile *f, void *arg), void *arg)
{
    List l = { .d = d, .each = each, .arg = arg };
    walk(d, d->root_lsn, d->root_size, list_one, &l);
}
