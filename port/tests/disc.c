/* Checks that two images of the same disc read the same: every sector in order, then parts of files here and there, as the game reads.
   gcc -O2 -w -o disc_test tests/disc.c disc/disc.c disc/chd.c disc/libchdr/unity.c
   disc_test ONE [OTHER] [FROM COUNT]      FROM COUNT: only these sectors, times 1000. Without OTHER: opens it and says what it is */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "../disc/disc.h"

static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
static struct { DiscFile f; char name[64]; } file[2][2048];
static int files[2];
static void add(const char *p, const DiscFile *f, void *a) { int k = *(int *)a; if (files[k] < 2048) { file[k][files[k]].f = *f; snprintf(file[k][files[k]++].name, 64, "%s", p); } }

int main(int c, char **v)
{
    const char *why = "";
    Disc *d[2] = { 0 };
    static uint8_t b[2][64 * DISC_SECTOR + 16];
    uint32_t from = 0, count = 0xFFFFFFFF, at, bad = 0, seed = 1;
    double t[2] = { 0 }, t0;
    int n = c > 2 ? 2 : 1;
    if (c < 2) return 2;
    for (int k = 0; k < n; k++) {
        t0 = now();
        if (!(d[k] = disc_open(v[k + 1], &why))) { printf("%s: %s\n", v[k + 1], why); return 1; }
        printf("%s: open in %.1f ms\n", v[k + 1], now() - t0);
        disc_list(d[k], add, &k);
    }
    printf("%d files, %s\n", files[0], file[0][0].name);
    if (n < 2) {
        for (int i = 0; i < files[0]; i++) for (uint32_t o = 0; o < file[0][i].f.size; o += 65536) {
            uint32_t k = file[0][i].f.size - o;
            if (!disc_read_at(d[0], &file[0][i].f, o, k < 65536 ? k : 65536, b[0])) { printf("%s: can't be read from %u on\n", file[0][i].name, o); bad = 1; break; }
        }
        disc_close(d[0]);
        return bad;
    }
    if (files[0] != files[1] || memcmp(file[0], file[1], sizeof *file[0] * files[0])) { printf("different files\n"); return 1; }
    if (c > 4) { from = atoi(v[3]) * 1000; count = atoi(v[4]) * 1000; }
    for (at = from; at - from < count; at += 32) {
        int ok[2];
        for (int k = 0; k < 2; k++) { t0 = now(); ok[k] = disc_read(d[k], at, 32, b[k]); t[k] += now() - t0; }
        if (!ok[0]) break;                      /* the end */
        if (!ok[1] || memcmp(b[0], b[1], 32 * DISC_SECTOR)) { if (bad++ < 5) printf("sectors from %u differ%s\n", at, ok[1] ? "" : ": not read"); }
    }
    printf("%u sectors compared, %u pieces differ; %.0f and %.0f MB/s\n", at - from, bad, (at - from) / 512.0 / t[0] * 1e3, (at - from) / 512.0 / t[1] * 1e3);
    for (int i = 0; i < 40000; i++) {
        uint32_t f, off, len, o = i & 15;
#define RND(m) ((seed = seed * 1103515245 + 12345), (uint32_t)(((uint64_t)seed * (m)) >> 32))
        f = RND(files[0]); if (!file[0][f].f.size) continue;
        off = RND(file[0][f].f.size); len = i & 1 ? RND(5000) : RND(100000); if (len > file[0][f].f.size - off) len = file[0][f].f.size - off;
        memset(b[0], 1, 8); memset(b[1], 1, 8);
        if (!disc_read_at(d[0], &file[0][f].f, off, len, b[0] + o)) continue;
        if (i % 7 == 0) disc_warm(d[1], &file[0][f].f, off, len);
        if (!disc_read_at(d[1], &file[0][f].f, off, len, b[1] + o) || memcmp(b[0] + o, b[1] + o, len)) { if (bad++ < 5) printf("%s, %u bytes at %u differ\n", file[0][f].name, len, off); }
    }
    printf(bad ? "FAILED\n" : "same\n");
    disc_close(d[0]); disc_close(d[1]);
    return bad != 0;
}
