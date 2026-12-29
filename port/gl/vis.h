/* Skips room geometry that is never visible from the current camera, using precomputed data in vis.bin.
   Each entry is keyed by room, cut and room model state, and holds the camera bounds plus a list of parts with their
   visibility (1: front faces only, 2: hidden). No matching entry, or the camera out of bounds: everything is drawn.
   CVX_VIS=0 disables this. tools/vis makes the file. */
/* People, weapons, doors: one view for all of them everywhere, with the parts whose backs were never seen in all recordings */
#define THINGS 0x7415163Du
typedef struct { uint32_t key; float lo[3], hi[3]; uint32_t first, n; } Vis;
static Vis *vis; static uint32_t *vis_parts; static int *vis_same;                 /* the first view with the same list */
 static int nvis, vis_id, vis_things, vis_other, room_draw; static uint32_t vis_key;
#ifdef CVX_RECORD                                      /* tools/vis: how vis.bin is made */
extern int vis_rec(void); extern uint32_t vis_other_key; extern void vis_room(int, uint32_t, const float *, int), vis_tag(int, int, uint32_t, uint32_t, int); extern int tour_wait, tour_wide, vis_scene;
#else
#define vis_rec() 0
#define vis_room(a, b, c, d) ((void)0)
#define vis_tag(a, b, c, d, e) ((void)0)
#endif
static void vis_load(void)
{
    const char *e = getenv("CVX_VIS"); uint32_t h[4]; FILE *f = e && !strcmp(e, "0") ? NULL : fopen(e ? e : "vis.bin", "rb"); if (!f) return;
    if (fread(h, 4, 4, f) == 4 && h[0] == 0x31535643 && h[1] < 100000 && h[2] < 50000000) {
        vis = malloc(h[1] * sizeof *vis); vis_parts = malloc(h[2] * 4 + 4);
        if (vis && vis_parts && fread(vis, sizeof *vis, h[1], f) == h[1] && fread(vis_parts, 4, h[2], f) == h[2]) nvis = h[1];
        int *at = calloc(h[2] + 1, sizeof *at); vis_same = malloc(h[1] * sizeof *vis_same); if (!at || !vis_same) nvis = 0;
        for (int i = 0; i < nvis; i++) { if (vis[i].first > h[2] || vis[i].n > h[2] - vis[i].first) { nvis = 0; break; } int *a = &at[vis[i].first]; if (!*a) *a = i + 1; vis_same[i] = *a; }
        free(at); for (int i = 0; i < nvis; i++) if (vis[i].key == THINGS) vis_things = i + 1;
    }
    fclose(f); fprintf(stderr, "vis.bin: %d views\n", nvis);
}
/* the room model's objects as they are now */
static uint32_t room_state(void)
{
    const NJS_CNK_OBJECT *o = rom->mdl.objP; uint32_t a = 0x9E3779B9u + sys->stg_no * 100 + sys->rom_no, w[11];
    for (int i = 0; i < (int)rom->mdl.obj_num; i++, o++) {
        memcpy(w, o, 44); w[1] = w[1] ? w[1] - (uint32_t)(uintptr_t)rom->mdl.objP : 0;
        for (int k = 0; k < 11; k++) { a = (a ^ w[k]) * 0x01000193u; a ^= a >> 15; }
    }
    return a;
}
/* A scene's camera goes the same way every time: its view is known by where it is, in small steps. */
static uint32_t scene_pose(void)
{
    int q[10] = { floorf(cam.px * 0.25f), floorf(cam.py * 0.25f), floorf(cam.pz * 0.25f), floorf(cam.ofx * 0.25f), floorf(cam.ofy * 0.25f), floorf(cam.ofz * 0.25f),
        (cam.ax & 0xFFFF) >> 9, (cam.ay & 0xFFFF) >> 9, (cam.az & 0xFFFF) >> 9, (cam.pers & 0xFFFF) >> 9 };
    uint32_t a = 0x5CE7E000u; for (int i = 0; i < 10; i++) { a = (a ^ (uint32_t)q[i]) * 0x01000193u; a ^= a >> 15; }
    return a;
}
int cvx_room_now;
void cvx_room(int in)
{
    static int on; float c[3] = { cam.px, cam.py, cam.pz };
    if (!on) { on = 1; vis_load(); }
    extern int cvx_view; if (in) cvx_view = (sys->st_flg & 1) || (sys->gm_flg & 0x40) ? 1 : 2;
    room_draw = cvx_room_now = in; if (!in) { if (vis_id && cvx_view == 2) cvx_view = 3; vis_room(0, 0, c, 0); return; }
    vis_id = 0; vis_key = 0; vis_other = vis_things;    /* the room comes first in a frame, then people and objects */
#ifdef CVX_RECORD
    vis_other_key = THINGS;
#endif
    /* the game's own cameras at rest: no scene, first person, monitor or door, and not on the way from one cut to the next */
    if ((!nvis && !vis_rec()) || !rom->mdl.objP) { vis_room(1, 0, c, 0); return; }
    int scene = (sys->st_flg & 1) || (sys->gm_flg & 0x40);
    if (!scene && (!(sys->sp_flg & 0x40) || (cam.flg & 0x80000047))) { vis_room(1, 0, c, 0); return; }
    vis_key = (room_state() ^ (scene ? scene_pose() : (uint32_t)(cam.ncut * 2 + (cam.camver != 0) + 1))) * 0x85EBCA6Bu | 1;
    /* two sets: the camera as the cut's own areas move it; and (the key's bit 0 clear, so it comes first) from anywhere in the room, as after
       an event that switches the areas off and leaves the last cut on */
    int a = 0, b = nvis;
    while (a < b) { int m = (a + b) >> 1; if (vis[m].key < (vis_key & ~1u)) a = m + 1; else b = m; }
    for (; a < nvis && (vis[a].key | 1) == vis_key; a++) { for (b = 0; b < 3; b++) if (c[b] < vis[a].lo[b] || c[b] > vis[a].hi[b]) break; if (b == 3) vis_id = vis_same[a]; }
    if (scene && vis_id) vis_other = vis_id;                /* a scene is the same every time, people too */
#ifdef CVX_RECORD
    if (scene) vis_other_key = vis_key;
    if (vis_rec()) { vis_scene = scene; if (tour_wait) vis_key = vis_id = 0; else if (tour_wide) vis_key &= ~1u; vis_room(1, vis_key, c, vis_id); }
#endif
}
static int vis_state(const Vis *v, uint32_t name)
{
    const uint32_t *p = vis_parts + v->first; int a = 0, b = v->n; name &= ~3u;
    while (a < b) { int m = (a + b) >> 1; if (p[m] < name) a = m + 1; else b = m; }
    return a < (int)v->n && (p[a] & ~3u) == name ? p[a] & 3 : 0;
}
static inline int is_back(const RV *a, const RV *b, const RV *c)                /* x, y times w: right for any w over 0 */
{
    return a->x * (b->y * c->w - c->y * b->w) - a->y * (b->x * c->w - c->x * b->w) + a->w * (b->x * c->y - c->x * b->y) > 0;
}
