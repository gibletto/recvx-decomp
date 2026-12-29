/* Recorder for vis.bin (PC builds with -DCVX_RECORD=ON; record.sh runs it). Included by gl/rd.c.
   CVX_VISREC=file: every solid triangle of the room model goes into a software depth buffer, and the pixels that each part
   (gl/cnk_mesh.h) still holds at the end of the frame are counted, front and back faces apart. People and objects get a
   buffer of their own: doors, objects and enemies may move away, so they never hide the room.
   Lines in the file:
     K key, camera bounds, frames                       (S: the same for a cutscene, in the order they came)
     P key, part, frames in view, most front pixels, most back pixels, pixels drawn
     E key, part, what vis.bin says, frames it was wrong in, most pixels     (with CVX_VIS=vis.bin: a check of that file)
     C totals for the check
   make.py turns these into vis.bin. */
#include <math.h>
typedef struct { uint32_t key, name; int pics, front, back, at, says, bad, most; double px; } VPart;
typedef struct { uint32_t key; float lo[3], hi[3]; int pics, scene; } VKey;
enum { VPS = 1 << 21, VKS = 16384 }; int vis_scene; uint32_t vis_other_key;
static VPart *vq; static VKey vk[VKS]; static int nvk, nvq, vpic, *vtag, *vid; static float *vz, *tz; static int *tid; static const char *vfile;
int vis_rec(void)
{
    static int on = -1;
    if (on < 0 && (on = (vfile = getenv("CVX_VISREC")) != NULL)) {
        vq = calloc(VPS, sizeof *vq); vtag = calloc(RD_VMAX + 16, 4); vz = malloc(W * H * 4); vid = calloc(W * H, 4);
        tz = malloc(W * H * 4); tid = calloc(W * H, 4); for (int i = 0; i < W * H; i++) vz[i] = tz[i] = 1;
    }
    return on;
}
static long long vclaims, vpics_known;
static VKey *vis_key_of(uint32_t key) { for (int i = 0; i < nvk; i++) if (vk[i].key == key) return &vk[i]; if (nvk >= VKS) return NULL; vk[nvk].key = key; return &vk[nvk++]; }
/* vertices base.. are of the part with that name */
void vis_tag(int base, int n, uint32_t key, uint32_t name, int says)
{
    unsigned h = (key * 0x85EBCA6Bu ^ name * 0x9E3779B1u) >> 11;
    if (vis_scene && key == 0x7415163Du) return;
    if (!key || !name || nvq > VPS / 2) return;
    while (!h || (vq[h].name && (vq[h].name != name || vq[h].key != key))) h = (h + 1) & (VPS - 1);
    if (!vq[h].name) { vq[h].name = name; vq[h].key = key; nvq++; }
    vq[h].says = says; vclaims += says != 0;
    for (int i = 0; i < n; i++) vtag[base + i] = h;
}
static int vis_in;                                      /* the room model is being drawn */
static void vis_draw(RDKey k, const uint32_t *ix, int n)
{
    int solid = !(k.s.flags & (RD_BLEND | RD_NOZW | RD_LINE)), holes = (k.s.flags & RD_TEX) && !rd_tex[k.s.tex].opaque;
    for (int j = 0; j < n && solid; j += 3) {
        const RV *v[3] = { rd_vb + ix[j], rd_vb + ix[j + 1], rd_vb + ix[j + 2] }; float x[3], y[3], z[3]; int m, h = vtag[ix[j]];
        if (holes) { if (h) vq[h].front = vq[h].back = 1 << 20; continue; }     /* what is seen through covers nothing, and is always drawn */
        for (m = 0; m < 3; m++) { float w = v[m]->w; if (w <= 0) break; x[m] = v[m]->x / w; y[m] = v[m]->y / w; z[m] = v[m]->z / w; }
        if (m < 3) continue;
        double d = ((double)x[1] - x[0]) * (y[2] - y[0]) - ((double)x[2] - x[0]) * (y[1] - y[0]); if (d == 0) continue;
        int back = d > 0, in = 0, y0 = ceilf(fminf(y[0], fminf(y[1], y[2])) - .5f), y1 = floorf(fmaxf(y[0], fmaxf(y[1], y[2])) - .5f); if (y0 < 0) y0 = 0; if (y1 >= H) y1 = H - 1;
        double zx = ((z[1] - z[0]) * (double)(y[2] - y[0]) - (z[2] - z[0]) * (double)(y[1] - y[0])) / d, zy = ((z[2] - z[0]) * (double)(x[1] - x[0]) - (z[1] - z[0]) * (double)(x[2] - x[0])) / d;
        for (int yy = y0; yy <= y1; yy++) {
            double py = yy + .5, a = 1e9, b = -1e9;
            for (m = 0; m < 3; m++) { int q = (m + 1) % 3; if ((y[m] <= py) != (y[q] <= py)) { double e = x[m] + (py - y[m]) * (x[q] - x[m]) / (y[q] - y[m]); if (e < a) a = e; if (e > b) b = e; } }
            if (b < a) continue;
            int x0 = a < 0 ? 0 : (int)ceil(a - .5), x1 = b > W ? W : (int)ceil(b - .5); in += x1 > x0 ? x1 - x0 : 0;
            float *Z = (vis_in ? vz : tz) + yy * W; int *I = (vis_in ? vid : tid) + yy * W; double zz = z[0] + (x0 + .5 - x[0]) * zx + (py - y[0]) * zy;
            for (int xx = x0; xx < x1; xx++, zz += zx) if (zz <= Z[xx]) { Z[xx] = zz; I[xx] = h * 2 + back; }
        }
        if (h && in) { vq[h].px += in; if (vq[h].at != vpic + 1) { vq[h].at = vpic + 1; vq[h].pics++; } }
    }
    for (int j = 0; j < n; j++) vtag[ix[j]] = 0;
}
/* what holds a pixel in one of the two buffers is counted, and the buffer cleared: one for the room, one for everything else (only things hide
   things in it: a wall may be elsewhere next time) */
static int seen(float *vz, int *vid)
{
    static int *c, *list; int i, n = 0;
    if (!c) { c = calloc(VPS * 2, 4); list = malloc(W * H * 4); }
    for (i = 0; i < W * H; i++) { if (vid[i] > 1 && !c[vid[i]]++) list[n++] = vid[i]; vid[i] = 0; vz[i] = 1; }
    for (i = 0; i < n; i++) { VPart *q = &vq[list[i] >> 1]; int *m = list[i] & 1 ? &q->back : &q->front; if (c[list[i]] > *m) *m = c[list[i]]; if (q->says == 2 || (q->says == 1 && (list[i] & 1))) { if (c[list[i]] > 2) { q->bad++; if (c[list[i]] > q->most) q->most = c[list[i]]; } } c[list[i]] = 0; }
    return n;
}
static void vis_frame(void) { if (vis_rec()) { seen(tz, tid); vpic++; } }      /* a new frame, or the depth is cleared */
static int vis_rooms;
void vis_write(void)
{
    int i; if (!vis_rec()) return;
    FILE *f = fopen(vfile, "w"); if (!f) return;
    for (i = 0; i < nvk; i++) if (vk[i].pics) fprintf(f, "%c %08x %.3f %.3f %.3f %.3f %.3f %.3f %d\n", vk[i].scene ? 'S' : 'K', vk[i].key, vk[i].lo[0], vk[i].lo[1], vk[i].lo[2], vk[i].hi[0], vk[i].hi[1], vk[i].hi[2], vk[i].pics);
    for (i = 1; i < VPS; i++) if (vq[i].name && vq[i].pics) fprintf(f, "P %08x %08x %d %d %d %.0f\n", vq[i].key, vq[i].name, vq[i].pics, vq[i].front, vq[i].back, vq[i].px);
    for (i = 1; i < VPS; i++) if (vq[i].bad) fprintf(f, "E %08x %08x %d %d %d\n", vq[i].key, vq[i].name, vq[i].says, vq[i].bad, vq[i].most);
    fprintf(f, "C %lld %lld %d\n", vclaims, vpics_known, vis_rooms); fclose(f);
}
/* the room model begins (key 0: not to be recorded) and ends */
void vis_room(int in, uint32_t key, const float *cam, int known)
{
    static uint32_t now; int i;
    if (!vis_rec()) return;
    rd_flush(); vis_in = in; if (in && known) vpics_known++;
    if (in) { now = key; return; }
    static int rooms; seen(vz, vid); rooms++;
    VKey *k = now ? vis_key_of(now) : NULL;
    if (k) { for (i = 0; i < 3; i++) { if (!k->pics || cam[i] < k->lo[i]) k->lo[i] = cam[i]; if (!k->pics || cam[i] > k->hi[i]) k->hi[i] = cam[i]; } k->pics++; k->scene = vis_scene; }
    if (rooms % 200 == 0) vis_write();                  /* the program leaves without atexit */
    vis_rooms = rooms;
}
