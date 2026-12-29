/* libmc on top of a folder. Port 0 is a formatted card, port 1 is empty. Calls finish immediately, sceMcSync returns the result. */
#include <errno.h>
#include <dirent.h>
#include <sys/stat.h>
#include "host.h"
#ifdef _WIN32
#include <direct.h>
#define mkdir(p, m) _mkdir(p)
#endif

static int pending, cmd, result, seen[2];
static FILE *fp[4]; static char tmpn[4][300], realn[4][300];
static char cwd[128];

static const char *root(void)
{
    static char r[200];
    if (!*r) { const char *e = getenv("CVX_SAVE"); snprintf(r, sizeof r, "%s", e ? e : "save"); mkdir(r, 0755); }
    return r;
}
static void where(char *o, const char *name)
{
    const char *n = name; while (*n == '/') n++;
    if (*name == '/' || !*cwd) snprintf(o, 300, "%s/%s", root(), n); else snprintf(o, 300, "%s/%s/%s", root(), cwd, n);
    for (char *p = o; *p; p++) if (p[0] == '.' && p[1] == '.') *p = '_';
}
static int done(int c, int r) { pending = 1; cmd = c; result = r; return 0; }

int sceMcInit(void) { return 0; }
int sceMcSync(int mode, int *c, int *r)
{
    if (!pending) return -1;
    pending = 0; if (c) *c = cmd; if (r) *r = result;
    return 1;
}
int sceMcGetInfo(int port, int slot, int *type, int *avail, int *format)
{
    if (type) *type = port ? 0 : 2;
    if (avail) *avail = port ? 0 : 7000;                /* clusters of 1 KB */
    if (format) *format = !port;
    int first = !seen[port & 1]; seen[port & 1] = 1;
    return done(1, port ? -10 : first ? -1 : 0);
}
int sceMcOpen(int port, int slot, const char *name, int mode)
{
    int i; for (i = 0; i < 4 && fp[i]; i++);
    if (port || i == 4) return done(2, -4);
    where(realn[i], name); *tmpn[i] = 0;
    if (mode & 0x200 || (mode & 3) == 2) {              /* written beside the old file, which it replaces when closed */
        snprintf(tmpn[i], 300, "%.290s.new", realn[i]);
        fp[i] = fopen(tmpn[i], "wb");
    } else fp[i] = fopen(realn[i], "rb");
    return done(2, fp[i] ? i : -4);
}
int sceMcClose(int f)
{
    int bad = 0;
    if (f < 0 || f > 3 || !fp[f]) return done(3, -4);
    if (*tmpn[f]) { bad = fflush(fp[f]) || ferror(fp[f]); }
    bad |= fclose(fp[f]) != 0; fp[f] = NULL;
    if (*tmpn[f] && !bad) {
#ifdef _WIN32
        remove(realn[f]);
#endif
        bad = rename(tmpn[f], realn[f]) != 0;
#ifndef _WIN32
        sync();
#endif
    }
    return done(3, bad ? -5 : 0);
}
int sceMcRead(int f, void *b, int n) { return done(5, f < 0 || f > 3 || !fp[f] ? -4 : (int)fread(b, 1, n, fp[f])); }
int sceMcWrite(int f, const void *b, int n)
{
    if (f < 0 || f > 3 || !fp[f]) return done(6, -4);
    int k = fwrite(b, 1, n, fp[f]); return done(6, k == n ? k : -3);
}
int sceMcMkdir(int port, int slot, const char *name)
{
    char p[300]; if (port) return done(11, -4);
    where(p, name); return done(11, mkdir(p, 0755) ? errno == EEXIST ? -4 : -3 : 0);
}
int sceMcChdir(int port, int slot, const char *name, char *old)
{
    char p[300]; struct stat st;
    if (old) { old[0] = '/'; strcpy(old + 1, cwd); }
    if (port) return done(12, -4);
    where(p, name); int n = strlen(p); while (n > 1 && p[n - 1] == '/') p[--n] = 0;
    if (stat(p, &st) || !S_ISDIR(st.st_mode)) return done(12, -4);
    if (*name == '/') { while (*name == '/') name++; snprintf(cwd, sizeof cwd, "%s", name); }
    return done(12, 0);
}
static int match(const char *w, const char *s)
{
    if (!*w) return !*s;
    if (*w == '*') return match(w + 1, s) || (*s && match(w, s + 1));
    return *s && (*w == '?' || *w == *s) && match(w + 1, s + 1);
}
int sceMcGetDir(int port, int slot, const char *name, unsigned mode, int max, sceMcTblGetDir *t)
{
    char p[300], full[600], *w; int n = 0; DIR *d; struct dirent *e; struct stat st;
    if (port) return done(13, -4);
    where(p, name); w = strrchr(p, '/'); *w++ = 0;
    if (!(d = opendir(p))) return done(13, -4);
    /* "." and ".." come first, as on a card */
    for (int k = 0; k < 2 && n < max; k++) if (match(w, k ? ".." : ".") && strchr(p + strlen(root()), '/')) { memset(&t[n], 0, 64); strcpy(t[n].EntryName, k ? ".." : "."); t[n++].AttrFile = 0x8427; }
    while (n < max && (e = readdir(d))) {
        if (e->d_name[0] == '.' || strlen(e->d_name) > 31 || !match(w, e->d_name)) continue;
        size_t l = strlen(e->d_name); if (l > 4 && !strcmp(e->d_name + l - 4, ".new")) continue;
        snprintf(full, sizeof full, "%s/%s", p, e->d_name); if (stat(full, &st)) continue;
        memset(&t[n], 0, 64); strcpy(t[n].EntryName, e->d_name); t[n].FileSizeByte = st.st_size;
        t[n++].AttrFile = S_ISDIR(st.st_mode) ? 0x8427 : 0x8497;
    }
    closedir(d);
    return done(13, n);
}
int sceMcFormat(int port, int slot) { return done(16, port ? -4 : 0); }
int sceMcUnformat(int port, int slot) { return done(17, port ? -4 : 0); }
int sceMcDelete(int port, int slot, const char *name) { char p[300]; if (port) return done(15, -4); where(p, name); return done(15, remove(p) ? -4 : 0); }
