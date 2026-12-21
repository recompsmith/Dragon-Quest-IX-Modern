/* Copyright (C) 2026 recompsmith, TitanFr199. SPDX-License-Identifier: GPL-3.0-or-later */
/* The world map (worldmap.h). Its data is made by tools/worldmap from the
 * player's ROM (never kept in the project), in game/worldmap/:
 *   world.png     the picture: the world model O00 from above (5626 x 2948)
 *   zones.png     the regions, one pixel per ZC x ZC of the picture (grey: the
 *                 region's number in worldmap.txt, 0: sea)
 *   hmap.bin      the model's ground heights and how the picture was framed
 *                 ("WMH1", w, h, then hx0 hz0 HR org0 org2 ppu tilt 0, then
 *                 the heights x 256, s16)
 *   worldmap.txt  tab-separated: size W H ZC / langs / affine a0..a5 (a
 *                 field's x, z plus its offset -> the model's) / field F ox oz /
 *                 zone n x y F,F name x5 / place kind code x y F name x5 /
 *                 spot num item F x,y ... name x5 / grotto id F x y
 *   icons/<item>.png, medals/<place code>.png
 * Drawn on the CPU into the window's picture (like the journal), only when
 * something changed. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "nds.h"
#include "journal.h"
#include "mapmarks.h"
#include "worldmap.h"
#include "stb_image.h"

#define DIR "worldmap/"
#define MAXL 9                                                   /* the picture's halvings */
#define NLANG 5

typedef struct { char code[8]; int ox, oz; } Field;
typedef struct { int x, y; char fs[96]; char name[NLANG][48]; } Zone;
typedef struct { char kind[12], code[8], field[8]; int x, y, hasf; float fx, fz; char name[NLANG][48]; } Place;   /* fx, fz: on its own field (the way in) */
typedef struct { int num, item, n, hasf; char field[8]; int x[8], y[8]; float fx[8], fz[8]; char name[NLANG][40]; } Spot;
typedef struct { int id, x, y, hasf; float fx, fz; char field[8]; } Grotto;
typedef struct { uint8_t* px; int w, h; } Pic;                    /* RGBA (stb_image) */

static int g_tried, g_ok;                                        /* worldmap.txt read (tick) */
static int g_W, g_H, g_ZC;
static double g_aff[6];
static Field* g_fields; static int g_nfields;
static Zone* g_zones; static int g_nzones;
static Place* g_places; static int g_nplaces;
static Spot* g_spots; static int g_nspots;
static Grotto* g_grottos; static int g_ngrottos;
static uint8_t* g_zone; static int g_zw, g_zh;                   /* zones.png */
static int16_t* g_hm; static int g_hw, g_hh; static float g_hx0, g_hz0, g_hr, g_org0, g_org2, g_ppu, g_tilt;
static uint8_t* g_lv[MAXL]; static int g_lw[MAXL], g_lh[MAXL], g_nlv;   /* the picture, RGB, and its halvings (when first opened) */
static Pic* g_icon; static int* g_icon_key; static int g_nicon;   /* item icons, read when first shown */
static Pic* g_medal; static char (*g_medal_code)[8]; static int g_nmedal;

/* the fog: one byte per region cell (zones.png's), 1 seen */
static float* g_soft; static int g_soft_dirty = 1;              /* the fog's edge, softened (seen, blurred) */
static uint8_t* g_seen; static int g_slot = 1, g_seen_slot = -1, g_seen_dirty; static uint64_t g_seen_saved_at;
int g_worldmap_fog = 1, g_worldmap_grottos = 0;                  /* settings.ini worldmap_fog_on (on by default), worldmap_grottos (off) */
int g_worldmap_noui = 0;                                          /* settings.ini worldmap_hide_ui: only the map, a button to bring the rest back */

/* the gathering spots' states, from the save: where it keeps each (learnt on
 * their fields, saves/worldmap-spots.txt; the others from those, when their
 * places line up), and the field's now */
static uint32_t* g_spot_addr; static int g_spots_learnt_dirty;
static char g_now_field[8]; static int* g_spot_now;                /* (the field the hero is on: its spots' sparkles now, -1 unknown) */
/* the treasure map followed */
static int g_tm_on, g_tm_found; static float g_tm_x, g_tm_y;

/* the hero */
static int g_hero_ok; static float g_hero_x, g_hero_y; static float g_last_rx = -1e9f, g_last_ry = -1e9f;

/* the view */
static int g_open, g_dirty = 1;
static float g_vx, g_vy, g_k;                                    /* the window's middle on the picture, its pixels per window pixel */
static int g_pw, g_ph; static uint8_t* g_out;
static float g_mx = -1, g_my = -1; static int g_mouse_live, g_drag; static float g_drag_x, g_drag_y;
static uint64_t g_ticks;

static int lang(void) { return g_fw_language >= 1 && g_fw_language <= 5 ? g_fw_language - 1 : 0; }

/* ---------------------------------------------------------------- reading */
static char* slurp(const char* file, long* n) {
    FILE* f = fopen(file, "rb"); if (!f) return NULL;
    fseek(f, 0, SEEK_END); long s = ftell(f); fseek(f, 0, SEEK_SET);
    char* d = s > 0 ? malloc((size_t)s + 1) : NULL;
    if (d && fread(d, 1, (size_t)s, f) != (size_t)s) { free(d); d = NULL; }
    fclose(f);
    if (d) { d[s] = 0; if (n) *n = s; }
    return d;
}

static int split(char* s, char** f, int max) {                  /* tabs -> fields (in place) */
    int n = 0;
    while (n < max) { f[n++] = s; char* t = strchr(s, '\t'); if (!t) break; *t = 0; s = t + 1; }
    return n;
}

#define GROW(arr, n) do { void* q_ = realloc(arr, sizeof *(arr) * (size_t)((n) + 1)); if (!q_) goto done; (arr) = q_; } while (0)

static void load_text(void) {
    char* d = slurp(DIR "worldmap.txt", NULL);
    if (!d) return;
    for (char* line = d; line && *line; ) {
        char* nl = strchr(line, '\n'); if (nl) *nl = 0;
        size_t L = strlen(line); if (L && line[L - 1] == '\r') line[L - 1] = 0;
        char* f[24]; int n = line[0] == '#' ? 0 : split(line, f, 24);
        if (n >= 4 && !strcmp(f[0], "size")) { g_W = atoi(f[1]); g_H = atoi(f[2]); g_ZC = atoi(f[3]); }
        else if (n >= 7 && !strcmp(f[0], "affine")) for (int i = 0; i < 6; i++) g_aff[i] = atof(f[1 + i]);
        else if (n >= 4 && !strcmp(f[0], "field")) {
            GROW(g_fields, g_nfields); Field* x = &g_fields[g_nfields++];
            snprintf(x->code, sizeof x->code, "%s", f[1]); x->ox = atoi(f[2]); x->oz = atoi(f[3]);
        } else if (n >= 5 + NLANG && !strcmp(f[0], "zone")) {
            GROW(g_zones, g_nzones); Zone* z = &g_zones[g_nzones++];
            z->x = atoi(f[2]); z->y = atoi(f[3]); snprintf(z->fs, sizeof z->fs, "%s", f[4]);
            for (int l = 0; l < NLANG; l++) snprintf(z->name[l], sizeof z->name[l], "%s", f[5 + l]);
        } else if (n >= 6 + NLANG && !strcmp(f[0], "place")) {
            GROW(g_places, g_nplaces); Place* p = &g_places[g_nplaces++];
            snprintf(p->kind, sizeof p->kind, "%s", f[1]); snprintf(p->code, sizeof p->code, "%s", f[2]);
            p->x = atoi(f[3]); p->y = atoi(f[4]); snprintf(p->field, sizeof p->field, "%s", f[5]);
            for (int l = 0; l < NLANG; l++) snprintf(p->name[l], sizeof p->name[l], "%s", f[6 + l]);
            p->hasf = n > 6 + NLANG && sscanf(f[6 + NLANG], "%f,%f", &p->fx, &p->fz) == 2;
        } else if (n >= 5 + NLANG && !strcmp(f[0], "spot")) {
            GROW(g_spots, g_nspots); Spot* s = &g_spots[g_nspots++]; memset(s, 0, sizeof *s);
            s->num = atoi(f[1]); s->item = atoi(f[2]); snprintf(s->field, sizeof s->field, "%s", f[3]);
            for (char* q = f[4]; q && *q && s->n < 8; ) {
                int a, b; if (sscanf(q, "%d,%d", &a, &b) == 2) { s->x[s->n] = a; s->y[s->n] = b; s->n++; }
                q = strchr(q, ' '); if (q) q++;
            }
            for (int l = 0; l < NLANG; l++) snprintf(s->name[l], sizeof s->name[l], "%s", f[5 + l]);
            if (n > 5 + NLANG) {
                int j = 0;
                for (char* q = f[5 + NLANG]; q && *q && j < 8; j++) { if (sscanf(q, "%f,%f", &s->fx[j], &s->fz[j]) != 2) break; q = strchr(q, ' '); if (q) q++; }
                s->hasf = j == s->n;
            }
        } else if (n >= 5 && !strcmp(f[0], "grotto")) {
            GROW(g_grottos, g_ngrottos); Grotto* g = &g_grottos[g_ngrottos++];
            g->id = atoi(f[1]); snprintf(g->field, sizeof g->field, "%s", f[2]); g->x = atoi(f[3]); g->y = atoi(f[4]);
            g->hasf = n > 5 && sscanf(f[5], "%f,%f", &g->fx, &g->fz) == 2;
        }
        line = nl ? nl + 1 : NULL;
    }
done:
    free(d);
}

static int load_hmap(void) {
    long n = 0; char* d = slurp(DIR "hmap.bin", &n);
    if (!d || n < 44 || memcmp(d, "WMH1", 4)) { free(d); return 0; }
    uint32_t w, h; float v[8];
    memcpy(&w, d + 4, 4); memcpy(&h, d + 8, 4); memcpy(v, d + 12, 32);
    if ((long)(44 + (size_t)w * h * 2) > n || !w || !h) { free(d); return 0; }
    g_hw = (int)w; g_hh = (int)h; g_hx0 = v[0]; g_hz0 = v[1]; g_hr = v[2]; g_org0 = v[3]; g_org2 = v[4]; g_ppu = v[5]; g_tilt = v[6];
    g_hm = malloc((size_t)w * h * 2);
    if (!g_hm) { free(d); return 0; }
    memcpy(g_hm, d + 44, (size_t)w * h * 2);
    free(d);
    return 1;
}

static void ensure(void) {
    if (g_tried) return;
    g_tried = 1;
    load_text();
    int c;
    uint8_t* z = stbi_load(DIR "zones.png", &g_zw, &g_zh, &c, 1);
    g_zone = z;
    g_ok = g_W > 0 && g_H > 0 && g_ZC > 0 && g_zone && load_hmap() && g_nfields > 0;
    if (g_ok && (g_zw != (g_W + g_ZC - 1) / g_ZC && g_zw != g_W / g_ZC)) g_ok = 0;
    if (g_ok) { g_seen = calloc((size_t)g_zw * g_zh, 1); if (!g_seen) g_ok = 0; }
    LOG_INFO("worldmap: %s (%d places, %d regions, %d spots, %d grottos)\n", g_ok ? "ready" : "not made (game/worldmap)", g_nplaces, g_nzones, g_nspots, g_ngrottos);
}

int worldmap_available(void) { ensure(); return g_ok; }

static int load_picture(void) {
    if (g_nlv) return 1;
    int w, h, c;
    uint8_t* p = stbi_load(DIR "world.png", &w, &h, &c, 3);
    if (!p) return 0;
    g_lv[0] = p; g_lw[0] = w; g_lh[0] = h; g_nlv = 1;
    while (g_nlv < MAXL && g_lw[g_nlv - 1] > 64) {                 /* halvings (a box filter) */
        int pw = g_lw[g_nlv - 1], ph = g_lh[g_nlv - 1], nw = pw / 2, nh = ph / 2;
        uint8_t* s = g_lv[g_nlv - 1]; uint8_t* d = malloc((size_t)nw * nh * 3);
        if (!d) break;
        for (int y = 0; y < nh; y++) for (int x = 0; x < nw; x++) for (int k = 0; k < 3; k++) {
            const uint8_t* a = s + ((size_t)(2 * y) * pw + 2 * x) * 3 + k;
            d[((size_t)y * nw + x) * 3 + k] = (uint8_t)((a[0] + a[3] + a[(size_t)pw * 3] + a[(size_t)pw * 3 + 3] + 2) / 4);
        }
        g_lv[g_nlv] = d; g_lw[g_nlv] = nw; g_lh[g_nlv] = nh; g_nlv++;
    }
    return 1;
}

static const Pic* icon(int item) {
    for (int i = 0; i < g_nicon; i++) if (g_icon_key[i] == item) return g_icon[i].px ? &g_icon[i] : NULL;
    Pic* np = realloc(g_icon, sizeof(Pic) * (size_t)(g_nicon + 1)); if (!np) return NULL; g_icon = np;
    int* nk = realloc(g_icon_key, sizeof(int) * (size_t)(g_nicon + 1)); if (!nk) return NULL; g_icon_key = nk;
    char f[64]; snprintf(f, sizeof f, DIR "icons/%d.png", item);
    int c; Pic* p = &g_icon[g_nicon]; g_icon_key[g_nicon++] = item;
    p->px = stbi_load(f, &p->w, &p->h, &c, 4);
    return p->px ? p : NULL;
}

static const Pic* medal(const char* code) {
    for (int i = 0; i < g_nmedal; i++) if (!strcmp(g_medal_code[i], code)) return g_medal[i].px ? &g_medal[i] : NULL;
    Pic* np = realloc(g_medal, sizeof(Pic) * (size_t)(g_nmedal + 1)); if (!np) return NULL; g_medal = np;
    char (*nc)[8] = realloc(g_medal_code, sizeof *g_medal_code * (size_t)(g_nmedal + 1)); if (!nc) return NULL; g_medal_code = nc;
    char f[64]; snprintf(f, sizeof f, DIR "medals/%s.png", code);
    int c; Pic* p = &g_medal[g_nmedal]; snprintf(g_medal_code[g_nmedal++], 8, "%s", code);
    p->px = stbi_load(f, &p->w, &p->h, &c, 4);
    return p->px ? p : NULL;
}

/* ---------------------------------------------------------------- where things are */
static const Field* field_of(const char* code) {
    for (int i = 0; i < g_nfields; i++) if (!strncmp(g_fields[i].code, code, 3)) return &g_fields[i];
    return NULL;
}

static float ground(float xm, float zm) {                        /* the model's ground height there (a few samples' median) */
    float s[5]; int n = 0;
    static const float d[5][2] = { { 0, 0 }, { 0.5f, 0 }, { -0.5f, 0 }, { 0, 0.5f }, { 0, -0.5f } };
    for (int i = 0; i < 5; i++) {
        int x = (int)((xm + d[i][0] - g_hx0) * g_hr), y = (int)((zm + d[i][1] - g_hz0) * g_hr);
        if (x < 0) x = 0; if (y < 0) y = 0; if (x >= g_hw) x = g_hw - 1; if (y >= g_hh) y = g_hh - 1;
        int v = g_hm[(size_t)y * g_hw + x];
        s[n++] = v < -90 * 256 ? 0 : v / 256.0f;
    }
    for (int i = 1; i < n; i++) for (int j = i; j > 0 && s[j] < s[j - 1]; j--) { float t = s[j]; s[j] = s[j - 1]; s[j - 1] = t; }
    return s[n / 2];
}

/* a field's own x, z -> the picture's pixels */
static int field_to_map(const char* code, float x, float z, float* px, float* py) {
    const Field* f = field_of(code);
    if (!f) return 0;
    double X = x + f->ox, Z = z + f->oz;
    float xm = (float)(X * g_aff[0] + Z * g_aff[2] + g_aff[4]), zm = (float)(X * g_aff[1] + Z * g_aff[3] + g_aff[5]);
    float c = cosf(g_tilt * 3.14159265f / 180), s = sinf(g_tilt * 3.14159265f / 180), y = ground(xm, zm);
    *px = (xm - g_org0) * g_ppu; *py = (zm * c - y * s - g_org2) * g_ppu;
    return 1;
}

static int zone_at(float mx, float my) {
    int cx = (int)(mx / g_ZC), cy = (int)(my / g_ZC);
    if (cx < 0 || cy < 0 || cx >= g_zw || cy >= g_zh) return 0;
    return g_zone[(size_t)cy * g_zw + cx];
}

/* ---------------------------------------------------------------- the fog */
static void seen_file(char* f, size_t n) { snprintf(f, n, "saves/worldmap-seen-%d.bin", g_slot); }

static void seen_save(void) {
    if (!g_seen || g_seen_slot < 0 || !g_seen_dirty) return;
    char f[64]; seen_file(f, sizeof f);
    FILE* o = fopen(f, "wb"); if (!o) return;
    size_t n = (size_t)g_zw * g_zh; uint8_t b = 0;
    fwrite("WMS1", 1, 4, o); fwrite(&g_zw, 4, 1, o); fwrite(&g_zh, 4, 1, o);
    for (size_t i = 0; i < n; i++) { if (g_seen[i]) b |= (uint8_t)(1 << (i & 7)); if ((i & 7) == 7 || i == n - 1) { fputc(b, o); b = 0; } }
    fclose(o);
    g_seen_dirty = 0; g_seen_saved_at = g_ticks;
}

static void seen_load(void) {
    if (!g_seen) return;
    seen_save();                                                 /* (the slot left: its fog kept) */
    memset(g_seen, 0, (size_t)g_zw * g_zh);
    g_seen_slot = g_slot; g_seen_dirty = 0; g_last_rx = g_last_ry = -1e9f;
    char f[64]; seen_file(f, sizeof f);
    long n = 0; char* d = slurp(f, &n);
    int w = 0, h = 0;
    if (d && n >= 12 && !memcmp(d, "WMS1", 4)) { memcpy(&w, d + 4, 4); memcpy(&h, d + 8, 4); }
    if (d && w == g_zw && h == g_zh && n >= 12 + (long)(((size_t)w * h + 7) / 8))
        for (size_t i = 0; i < (size_t)w * h; i++) g_seen[i] = (uint8_t)((d[12 + i / 8] >> (i & 7)) & 1);
    free(d);
    g_dirty = 1; g_soft_dirty = 1;
}

void worldmap_set_slot(int slot) { if (slot != g_slot) { g_slot = slot; if (g_seen_slot >= 0) seen_load(); } }

static void reveal(float mx, float my, float r) {                /* the picture's pixels; r: the radius */
    int cx = (int)(mx / g_ZC), cy = (int)(my / g_ZC), R = (int)(r / g_ZC) + 1, any = 0;
    for (int y = cy - R; y <= cy + R; y++) for (int x = cx - R; x <= cx + R; x++) {
        if (x < 0 || y < 0 || x >= g_zw || y >= g_zh) continue;
        float dx = (x + 0.5f) * g_ZC - mx, dy = ((y + 0.5f) * g_ZC - my) * 1.3f;   /* (the slant: less deep than wide) */
        if (dx * dx + dy * dy > r * r) continue;
        uint8_t* s = &g_seen[(size_t)y * g_zw + x];
        if (!*s) { *s = 1; any = 1; }
    }
    if (any) { g_seen_dirty = 1; g_dirty = 1; g_soft_dirty = 1; }
}

/* ---------------------------------------------------------------- the spots' states */
static void spots_load(void) {
    g_spot_addr = calloc((size_t)(g_nspots ? g_nspots : 1), sizeof *g_spot_addr);
    g_spot_now = malloc(sizeof(int) * (size_t)(g_nspots ? g_nspots : 1));
    if (g_spot_now) for (int i = 0; i < g_nspots; i++) g_spot_now[i] = -1;
    char* d = slurp("saves/worldmap-spots.txt", NULL);
    for (char* l = d; l && *l; ) {
        char* nl = strchr(l, '\n'); if (nl) *nl = 0;
        char f[8]; int num, item; unsigned addr;
        if (g_spot_addr && sscanf(l, "%7s %d %d %x", f, &num, &item, &addr) == 4)
            for (int i = 0; i < g_nspots; i++) if (g_spots[i].num == num && g_spots[i].item == item && !strcmp(g_spots[i].field, f)) g_spot_addr[i] = addr;
        l = nl ? nl + 1 : NULL;
    }
    free(d);
}

static void spots_save(void) {
    if (!g_spots_learnt_dirty || !g_spot_addr) return;
    FILE* o = fopen("saves/worldmap-spots.txt", "w"); if (!o) return;
    fprintf(o, "# the world map: where the save keeps each gathering spot's state (field, number, item, address); learnt in play\n");
    for (int i = 0; i < g_nspots; i++) if (g_spot_addr[i]) fprintf(o, "%s %d %d %08x\n", g_spots[i].field, g_spots[i].num, g_spots[i].item, g_spot_addr[i]);
    fclose(o);
    g_spots_learnt_dirty = 0;
}

static int field_to_map(const char* code, float x, float z, float* px, float* py);

/* the hero's field: its spots, as the game has them now */
static void spots_learn(void) {
    MapGather G[32]; char code[16];
    int n = mapmarks_gather_list(G, 32, code, sizeof code);
    if (n <= 0 || !g_spot_addr || !g_spot_now) return;
    if (strncmp(g_now_field, code, 3)) { snprintf(g_now_field, sizeof g_now_field, "%.3s", code); for (int i = 0; i < g_nspots; i++) g_spot_now[i] = -1; g_dirty = 1; }
    for (int k = 0; k < n; k++) {
        float gx, gy;
        if (!field_to_map(code, G[k].x[0], G[k].z[0], &gx, &gy)) continue;
        int best = -1; float bd = 90;
        for (int i = 0; i < g_nspots; i++) {
            Spot* s = &g_spots[i];
            if (s->item != G[k].item || strncmp(s->field, code, 3)) continue;
            for (int j = 0; j < s->n; j++) { float d = hypotf(s->x[j] - gx, s->y[j] - gy); if (d < bd) { bd = d; best = i; } }
        }
        if (best < 0) continue;
        if (g_spot_addr[best] != G[k].save) { g_spot_addr[best] = G[k].save; g_spots_learnt_dirty = 1; }
        if (g_spot_now[best] != G[k].now) { g_spot_now[best] = G[k].now; g_dirty = 1; }
    }
    /* the others, when the learnt ones line up: the save keeps them in their numbers' order */
    int na = 0, i0 = -1, i1 = -1;
    for (int i = 0; i < g_nspots; i++) if (g_spot_addr[i]) { na++; if (i0 < 0 || g_spots[i].num < g_spots[i0].num) i0 = i; if (i1 < 0 || g_spots[i].num > g_spots[i1].num) i1 = i; }
    if (na >= 3 && g_spots[i1].num > g_spots[i0].num) {
        long dn = g_spots[i1].num - g_spots[i0].num, da = (long)g_spot_addr[i1] - (long)g_spot_addr[i0];
        if (da % dn == 0 && da / dn > 0 && da / dn <= 64) {
            long S = da / dn, A = (long)g_spot_addr[i0] - S * g_spots[i0].num; int all = 1;
            for (int i = 0; i < g_nspots && all; i++) if (g_spot_addr[i] && (long)g_spot_addr[i] != A + S * g_spots[i].num) all = 0;
            if (all) for (int i = 0; i < g_nspots; i++) if (!g_spot_addr[i]) { g_spot_addr[i] = (uint32_t)(A + S * g_spots[i].num); g_dirty = 1; }
        }
    }
    if (g_spots_learnt_dirty) spots_save();
}

/* a spot's places to show: bits (all its places when its state is unknown); 0: none (gathered, or not yet in the story) */
static int spot_mask(int i, int* known) {
    Spot* s = &g_spots[i]; int all = (1 << s->n) - 1;
    *known = 0;
    if (g_spot_now && g_spot_now[i] >= 0 && !strncmp(s->field, g_now_field, 3)) { *known = 1; return g_spot_now[i] & all; }
    if (!g_spot_addr || !g_spot_addr[i]) return all;
    int st = mapmarks_gather_state(g_spot_addr[i], s->n);
    *known = 1;
    return st < 0 ? 0 : st & all;
}

/* ---------------------------------------------------------------- the hero */
void worldmap_tick(void) {
    g_ticks++;
    if ((g_ticks & 7) && !g_open) return;                         /* (every 8 frames is plenty) */
    ensure();
    if (!g_ok) return;
    if (g_seen_slot != g_slot) seen_load();
    char code[16]; float x = 0, z = 0;
    int w = mapmarks_whereabouts(code, sizeof code, &x, &z);
    int ok = 0; float hx = 0, hy = 0, r = 0;
    if (w == 2) { ok = field_to_map(code, x, z, &hx, &hy); r = 150; }
    else if (w == 1) {                                           /* in a place: where the place is */
        for (int i = 0; i < g_nplaces && !ok; i++)
            if (!strncmp(g_places[i].code, code, 3)) { hx = (float)g_places[i].x; hy = (float)g_places[i].y; ok = 1; r = 90; }
    }
    if (ok != g_hero_ok || (ok && (fabsf(hx - g_hero_x) > 0.5f || fabsf(hy - g_hero_y) > 0.5f))) g_dirty = 1;
    g_hero_ok = ok; g_hero_x = hx; g_hero_y = hy;
    if (ok && (fabsf(hx - g_last_rx) > 12 || fabsf(hy - g_last_ry) > 12)) { reveal(hx, hy, r); g_last_rx = hx; g_last_ry = hy; }
    if (!g_spot_addr) spots_load();
    if (w == 2 && (g_open || !(g_ticks & 31))) spots_learn();
    if (w != 2 && g_now_field[0]) { g_now_field[0] = 0; g_dirty = 1; }
    {   int f, found; float tx, tz, px = 0, py = 0; char F[8];
        int on = mapmarks_tmap(&f, &tx, &tz, &found) && f > 20000 && f < 20100;
        if (on) { snprintf(F, sizeof F, "F%02d", f - 20000); on = field_to_map(F, tx, tz, &px, &py); }
        if (on != g_tm_on || (on && (found != g_tm_found || fabsf(px - g_tm_x) > 1 || fabsf(py - g_tm_y) > 1))) g_dirty = 1;
        g_tm_on = on; g_tm_found = found; g_tm_x = px; g_tm_y = py;
    }
    if (g_seen_dirty && g_ticks - g_seen_saved_at > 60 * 30) seen_save();   /* (every half minute at most) */
}

/* ---------------------------------------------------------------- the view */
static float k_fit(int w, int h) { float a = (float)g_W / w, b = (float)g_H / h; return a > b ? a : b; }
static float k_min(void) { return 0.3f; }                         /* the closest: a picture pixel ~3 window pixels */

static void clamp_view(void) {
    if (!g_pw) return;
    float kf = k_fit(g_pw, g_ph);
    if (g_k > kf) g_k = kf;
    if (g_k < k_min()) g_k = k_min();
    float hw = g_pw * g_k / 2, hh = g_ph * g_k / 2;
    if (hw * 2 >= g_W) g_vx = g_W / 2.0f; else { if (g_vx < hw) g_vx = hw; if (g_vx > g_W - hw) g_vx = g_W - hw; }
    if (hh * 2 >= g_H) g_vy = g_H / 2.0f; else { if (g_vy < hh) g_vy = hh; if (g_vy > g_H - hh) g_vy = g_H - hh; }
}

int worldmap_open(void) { return g_open; }

/* ---------------------------------------------------------------- what is shown (the panel's rows) */
enum { R_VILLAGE, R_CHATEAU, R_DONJON, R_LIEU, R_GROTTE, R_MAISON, R_SPOTS, R_GROTTOS, R_FOG, R_HIDE, R_N };
int g_worldmap_show = 0x7F;                                      /* settings.ini worldmap_show: bits R_VILLAGE..R_SPOTS (all by default) */
static int g_focus = -1;                                         /* the panel's row chosen by keys / a controller (-1: the map has them) */
static int g_overlay_dirty = 1;                                  /* (only what is over the map to draw again: the base kept) */

/* the destination (the guide, guide.c): a place, a gathering spot, a grotto chosen on the map */
static struct { int on, what, i; char field[8]; float fx, fz, mx, my; } g_dest;
static int dest_from_hit(void);                                   /* (below: what is under the cursor) */

static int row_on(int r) {
    if (r == R_GROTTOS) return g_worldmap_grottos;
    if (r == R_FOG) return g_worldmap_fog;
    if (r == R_HIDE) return g_worldmap_noui;
    return (g_worldmap_show >> r) & 1;
}
static void row_toggle(int r) {
    if (r == R_GROTTOS) g_worldmap_grottos = !g_worldmap_grottos;
    else if (r == R_FOG) g_worldmap_fog = !g_worldmap_fog;
    else if (r == R_HIDE) { g_worldmap_noui = !g_worldmap_noui; g_focus = -1; }
    else if (r >= 0 && r < R_GROTTOS) g_worldmap_show ^= 1 << r;
    g_dirty = 1;
}
static int kind_row(const char* k) {
    return !strcmp(k, "village") ? R_VILLAGE : !strcmp(k, "chateau") ? R_CHATEAU : !strcmp(k, "donjon") ? R_DONJON :
           !strcmp(k, "grotte") ? R_GROTTE : !strcmp(k, "maison") ? R_MAISON : !strcmp(k, "puits") ? -1 : R_LIEU;
}

/* the keys' bar: the frontend's picture of the player's own keys (keybar.c, premultiplied RGBA) */
static const uint8_t* g_kb; static int g_kbw, g_kbh, g_keys_pad;
void worldmap_set_keybar(const uint8_t* rgba, int w, int h, int pad, int changed) {
    g_kb = rgba; g_kbw = w; g_kbh = h;
    if (changed || pad != g_keys_pad) g_overlay_dirty = 1;
    g_keys_pad = pad;
}

void worldmap_toggle(void) {
    ensure();
    if (!g_ok && !g_open) return;
    if (g_open) { g_open = 0; seen_save(); g_dirty = 1; return; }
    if (!load_picture()) return;
    g_open = 1; g_dirty = 1; g_mouse_live = 0; g_drag = 0; g_focus = -1;
    worldmap_tick();
    g_k = 1.2f;                                                  /* (near the hero, a little closer than the whole) */
    if (g_hero_ok) { g_vx = g_hero_x; g_vy = g_hero_y; } else { g_vx = g_W / 2.0f; g_vy = g_H / 2.0f; g_k = 1e9f; }
    clamp_view();
}

void worldmap_show_tmap(void) {
    if (!g_open) return;
    worldmap_tick();
    if (!g_tm_on) return;
    g_vx = g_tm_x; g_vy = g_tm_y; g_k = 1.0f; clamp_view(); g_mouse_live = 0; g_dirty = 1;
}

static void zoom_at(float sx, float sy, float f) {               /* f < 1: closer; (sx, sy) stays where it is */
    float mx = g_vx + (sx - g_pw / 2.0f) * g_k, my = g_vy + (sy - g_ph / 2.0f) * g_k;
    g_k *= f; clamp_view();
    g_vx = mx - (sx - g_pw / 2.0f) * g_k; g_vy = my - (sy - g_ph / 2.0f) * g_k;
    clamp_view(); g_dirty = 1;
}

static int zone_at(float mx, float my);
static void zoom_zone(int z) {                                   /* the view on a whole region */
    if (z < 1 || !g_pw) return;
    int x0 = g_zw, y0 = g_zh, x1 = -1, y1 = -1;
    for (int y = 0; y < g_zh; y++) for (int x = 0; x < g_zw; x++) if (g_zone[(size_t)y * g_zw + x] == z) { if (x < x0) x0 = x; if (x > x1) x1 = x; if (y < y0) y0 = y; if (y > y1) y1 = y; }
    if (x1 < 0) return;
    float w = (x1 - x0 + 1) * (float)g_ZC, h = (y1 - y0 + 1) * (float)g_ZC;
    g_vx = (x0 + x1 + 1) * g_ZC / 2.0f; g_vy = (y0 + y1 + 1) * g_ZC / 2.0f;
    float kx = w / (g_pw * 0.62f), ky = h / (g_ph * 0.72f);      /* (room left for the panel and the bars) */
    g_k = kx > ky ? kx : ky; clamp_view(); g_dirty = 1;
}

static float cur_x(void) { return g_mouse_live ? g_mx : g_pw / 2.0f; }
static float cur_y(void) { return g_mouse_live ? g_my : g_ph / 2.0f; }

int worldmap_input(int k) {
    if (!g_open) return 0;
    switch (k) {
    case WM_CLOSE: worldmap_toggle(); return 1;
    case WM_FOG: row_toggle(R_FOG); break;
    case WM_GROTTOS: row_toggle(R_GROTTOS); break;
    case WM_HERO: if (g_hero_ok) { g_vx = g_hero_x; g_vy = g_hero_y; if (g_k > 1.2f) g_k = 1.2f; clamp_view(); } break;
    case WM_ZOOM_IN: zoom_at(cur_x(), cur_y(), 0.8f); break;
    case WM_ZOOM_OUT: zoom_at(cur_x(), cur_y(), 1.25f); break;
    case WM_FILTERS: if (g_worldmap_noui) { g_worldmap_noui = 0; g_focus = -1; } else g_focus = g_focus < 0 ? 0 : -1; g_mouse_live = 0; break;
    case WM_UP: if (g_focus < 0) return 0; g_focus = (g_focus + R_N - 1) % R_N; break;
    case WM_DOWN: if (g_focus < 0) return 0; g_focus = (g_focus + 1) % R_N; break;
    case WM_OK:
        if (g_focus >= 0) row_toggle(g_focus);
        else if (dest_from_hit()) {}                              /* (a mark under the cursor: there, the destination) */
        else { float mx = g_vx + (cur_x() - g_pw / 2.0f) * g_k, my = g_vy + (cur_y() - g_ph / 2.0f) * g_k; zoom_zone(zone_at(mx, my)); }
        break;
    case WM_BACK:                                                /* back: out of the panel, out to the whole world, then closed */
        if (g_focus >= 0) g_focus = -1;
        else if (g_k < k_fit(g_pw, g_ph) * 0.98f) { g_k = 1e9f; clamp_view(); }
        else { worldmap_toggle(); return 1; }
        break;
    default: return 0;
    }
    g_dirty = 1; g_overlay_dirty = 1;
    return 1;
}

void worldmap_move(float dx, float dy, float zoom, float dt) {
    if (!g_open || !g_pw) return;
    if ((dx || dy) && g_focus < 0) {
        float sp = g_ph * 0.9f * dt;                             /* most of the window in a second, whatever the zoom */
        g_vx += dx * sp * g_k; g_vy += dy * sp * g_k; g_mouse_live = 0;
        clamp_view(); g_dirty = 1;
    }
    if (zoom) zoom_at(g_pw / 2.0f, g_ph / 2.0f, powf(2.0f, zoom * dt * 1.6f));
}

/* the panel's geometry (window pixels): its rows' tops, for the mouse */
static float g_pan_x, g_pan_y, g_pan_w, g_row_y0, g_row_h;

static float g_ui_bx, g_ui_by, g_ui_bs;                          /* (the "show the rest" button, with the UI hidden) */
static int panel_row_at(float x, float y) {
    if (g_worldmap_noui) return x >= g_ui_bx && x <= g_ui_bx + g_ui_bs && y >= g_ui_by && y <= g_ui_by + g_ui_bs ? R_HIDE : -1;
    if (x < g_pan_x || x > g_pan_x + g_pan_w || g_row_h <= 0) return -1;
    int r = (int)floorf((y - g_row_y0) / g_row_h);
    return y >= g_row_y0 && r >= 0 && r < R_N ? r : -1;
}

void worldmap_mouse(float x, float y, int left) {
    if (!g_open) return;
    if (left && g_drag) {
        if (fabsf(x - g_drag_x) + fabsf(y - g_drag_y) > 0) g_drag = 2;   /* (moved: a drag, not a click) */
        g_vx -= (x - g_drag_x) * g_k; g_vy -= (y - g_drag_y) * g_k; clamp_view(); g_dirty = 1;
    }
    if (left && !g_drag) g_drag = 1;
    if (!left) g_drag = 0;
    g_drag_x = x; g_drag_y = y;
    if (x != g_mx || y != g_my || !g_mouse_live) { g_mx = x; g_my = y; g_mouse_live = 1; g_focus = -1; g_overlay_dirty = 1; }
}

void worldmap_click(float x, float y, int button) {             /* 1 left (not a drag), 3 right */
    if (!g_open) return;
    g_mx = x; g_my = y; g_mouse_live = 1;
    if (button == 3) { worldmap_input(WM_BACK); return; }
    int r = panel_row_at(x, y);
    if (r >= 0) { row_toggle(r); g_overlay_dirty = 1; return; }
    if (!g_worldmap_noui && x >= g_pan_x && x <= g_pan_x + g_pan_w && y >= g_pan_y) return;   /* (the panel: nothing under it) */
    if (dest_from_hit()) { g_dirty = 1; g_overlay_dirty = 1; return; }
    float mx = g_vx + (x - g_pw / 2.0f) * g_k, my = g_vy + (y - g_ph / 2.0f) * g_k;
    zoom_zone(zone_at(mx, my));
}

void worldmap_wheel(float x, float y, float steps) {
    if (!g_open || !steps) return;
    g_mx = x; g_my = y; g_mouse_live = 1;
    zoom_at(x, y, powf(0.8f, steps));
}

int worldmap_panel_focused(void) { return g_open && g_focus >= 0; }

/* ---------------------------------------------------------------- drawing */
static uint8_t* g_t; static int g_tw, g_th;
static void put(int x, int y, uint32_t rgb, float a) {           /* premultiplied "over" */
    if (x < 0 || y < 0 || x >= g_tw || y >= g_th || a <= 0) return;
    if (a > 1) a = 1;
    uint8_t* p = &g_t[((size_t)y * g_tw + x) * 4]; float k = 1 - a;
    p[0] = (uint8_t)(((rgb >> 16) & 255) * a + p[0] * k + 0.5f);
    p[1] = (uint8_t)(((rgb >> 8) & 255) * a + p[1] * k + 0.5f);
    p[2] = (uint8_t)((rgb & 255) * a + p[2] * k + 0.5f);
    p[3] = (uint8_t)(255 * a + p[3] * k + 0.5f);
}

static void disc(float cx, float cy, float r, uint32_t rgb, float a) {
    for (int y = (int)floorf(cy - r - 1); y <= (int)ceilf(cy + r + 1); y++)
        for (int x = (int)floorf(cx - r - 1); x <= (int)ceilf(cx + r + 1); x++) {
            float d = sqrtf((x + 0.5f - cx) * (x + 0.5f - cx) + (y + 0.5f - cy) * (y + 0.5f - cy));
            float c = r + 0.5f - d; put(x, y, rgb, a * (c < 0 ? 0 : c > 1 ? 1 : c));
        }
}

static void poly(const float* px, const float* py, int n, uint32_t rgb, float a) {   /* 4x4 samples a pixel */
    float x0 = px[0], x1 = px[0], y0 = py[0], y1 = py[0];
    for (int i = 1; i < n; i++) { if (px[i] < x0) x0 = px[i]; if (px[i] > x1) x1 = px[i]; if (py[i] < y0) y0 = py[i]; if (py[i] > y1) y1 = py[i]; }
    for (int y = (int)floorf(y0); y <= (int)ceilf(y1); y++)
        for (int x = (int)floorf(x0); x <= (int)ceilf(x1); x++) {
            int in = 0;
            for (int s = 0; s < 16; s++) {
                float sx = x + (s % 4 + 0.5f) / 4, sy = y + (s / 4 + 0.5f) / 4; int c = 0;
                for (int i = 0, j = n - 1; i < n; j = i++)
                    if ((py[i] > sy) != (py[j] > sy) && sx < (px[j] - px[i]) * (sy - py[i]) / (py[j] - py[i]) + px[i]) c = !c;
                in += c;
            }
            if (in) put(x, y, rgb, a * in / 16.0f);
        }
}

static void star_shape(float cx, float cy, float r, uint32_t rgb, float a) {
    float px[10], py[10];
    for (int i = 0; i < 10; i++) {
        float ang = -1.5707963f + i * 0.6283185f, rr = (i & 1) ? r * 0.45f : r;
        px[i] = cx + cosf(ang) * rr; py[i] = cy + sinf(ang) * rr;
    }
    poly(px, py, 10, rgb, a);
}

/* a star: its coverage drawn once for its size (and its place within a pixel, by quarters), then stamped */
typedef struct { int key, w; float* a; } StarSprite;
static StarSprite g_stars[64]; static int g_nstars;
static void star(float cx, float cy, float r, uint32_t rgb, float a) {
    float fx = cx - floorf(cx), fy = cy - floorf(cy);
    int qx = (int)(fx * 4), qy = (int)(fy * 4), key = (int)lroundf(r * 8) << 4 | qx << 2 | qy;
    StarSprite* sp = NULL;
    for (int i = 0; i < g_nstars; i++) if (g_stars[i].key == key) { sp = &g_stars[i]; break; }
    if (!sp) {
        if (g_nstars == 64) { for (int i = 0; i < 64; i++) free(g_stars[i].a); g_nstars = 0; }
        int w = (int)ceilf(r * 2) + 4; float* m = calloc((size_t)w * w, sizeof(float));
        if (!m) { star_shape(cx, cy, r, rgb, a); return; }
        /* (its coverage: poly() into a scratch target) */
        uint8_t* buf = calloc((size_t)w * w * 4, 1); uint8_t* t0 = g_t; int tw0 = g_tw, th0 = g_th;
        if (!buf) { free(m); star_shape(cx, cy, r, rgb, a); return; }
        g_t = buf; g_tw = w; g_th = w;
        star_shape(w / 2.0f + (qx + 0.5f) / 4, w / 2.0f + (qy + 0.5f) / 4, r, 0xFFFFFF, 1);
        for (int i = 0; i < w * w; i++) m[i] = buf[i * 4 + 3] / 255.0f;
        g_t = t0; g_tw = tw0; g_th = th0; free(buf);
        sp = &g_stars[g_nstars++]; sp->key = key; sp->w = w; sp->a = m;
    }
    int x0 = (int)floorf(cx) - sp->w / 2, y0 = (int)floorf(cy) - sp->w / 2;
    for (int y = 0; y < sp->w; y++) for (int x = 0; x < sp->w; x++) { float c = sp->a[y * sp->w + x]; if (c > 0) put(x0 + x, y0 + y, rgb, a * c); }
}

static void blit(const Pic* p, float x, float y, float w, float h, float a) {   /* a picture, scaled (bilinear), straight alpha */
    if (!p) return;
    for (int Y = (int)floorf(y); Y < (int)ceilf(y + h); Y++)
        for (int X = (int)floorf(x); X < (int)ceilf(x + w); X++) {
            float u = (X + 0.5f - x) / w * p->w - 0.5f, v = (Y + 0.5f - y) / h * p->h - 0.5f;
            int u0 = (int)floorf(u), v0 = (int)floorf(v); float fu = u - u0, fv = v - v0;
            float c[4] = { 0, 0, 0, 0 };
            for (int k = 0; k < 4; k++) {
                int uu = u0 + (k & 1), vv = v0 + (k >> 1);
                if (uu < 0) uu = 0; if (vv < 0) vv = 0; if (uu >= p->w) uu = p->w - 1; if (vv >= p->h) vv = p->h - 1;
                float wgt = ((k & 1) ? fu : 1 - fu) * ((k >> 1) ? fv : 1 - fv);
                const uint8_t* q = p->px + ((size_t)vv * p->w + uu) * 4; float al = q[3] / 255.0f;
                c[0] += q[0] * al * wgt; c[1] += q[1] * al * wgt; c[2] += q[2] * al * wgt; c[3] += al * wgt;
            }
            if (c[3] <= 0.004f) continue;
            uint32_t rgb = (uint32_t)(c[0] / c[3]) << 16 | (uint32_t)(c[1] / c[3]) << 8 | (uint32_t)(c[2] / c[3]);
            put(X, Y, rgb, c[3] * a);
        }
}

static void soften(void) {                                       /* seen -> 0..1, its edge a few cells wide */
    if (!g_soft_dirty && g_soft) return;
    size_t n = (size_t)g_zw * g_zh;
    if (!g_soft) { g_soft = malloc(n * sizeof(float)); if (!g_soft) return; }
    float* t = malloc(n * sizeof(float)); if (!t) return;
    for (size_t i = 0; i < n; i++) g_soft[i] = g_seen[i];
    const int R = 3;
    for (int pass = 0; pass < 2; pass++) {
        for (int y = 0; y < g_zh; y++) {                          /* rows */
            float acc = 0; const float* a = g_soft + (size_t)y * g_zw; float* o = t + (size_t)y * g_zw;
            for (int x = -R; x < g_zw + R; x++) {
                int xi = x + R, xo = x - R - 1;
                if (xi < g_zw) acc += a[xi < 0 ? 0 : xi];
                if (xo >= 0) acc -= a[xo];
                if (x >= 0 && x < g_zw) { int lo = x - R < 0 ? 0 : x - R, hi = x + R >= g_zw ? g_zw - 1 : x + R; o[x] = acc / (hi - lo + 1); }
            }
        }
        for (int x = 0; x < g_zw; x++) {                          /* columns */
            float acc = 0;
            for (int y = -R; y < g_zh + R; y++) {
                int yi = y + R, yo = y - R - 1;
                if (yi < g_zh) acc += t[(size_t)yi * g_zw + x];
                if (yo >= 0) acc -= t[(size_t)yo * g_zw + x];
                if (y >= 0 && y < g_zh) { int lo = y - R < 0 ? 0 : y - R, hi = y + R >= g_zh ? g_zh - 1 : y + R; g_soft[(size_t)y * g_zw + x] = acc / (hi - lo + 1); }
            }
        }
    }
    free(t);
    g_soft_dirty = 0;
}

static float hash2(int x, int y) { uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u; h = (h ^ (h >> 13)) * 1274126177u; return (float)((h ^ (h >> 16)) & 0xFFFF) / 65535.0f; }
static float vnoise(float x, float y) {                            /* smooth value noise, 0..1 */
    int xi = (int)floorf(x), yi = (int)floorf(y); float fx = x - xi, fy = y - yi;
    fx = fx * fx * (3 - 2 * fx); fy = fy * fy * (3 - 2 * fy);
    float a = hash2(xi, yi), b = hash2(xi + 1, yi), c = hash2(xi, yi + 1), d = hash2(xi + 1, yi + 1);
    return (a * (1 - fx) + b * fx) * (1 - fy) + (c * (1 - fx) + d * fx) * fy;
}

/* the picture itself, the fog over what isn't seen */
static void draw_world(void) {
    float k = g_k; int L = 0;
    while (L + 1 < g_nlv && k >= 2) { k /= 2; L++; }               /* the halving that is about the window's size */
    const uint8_t* S = g_lv[L]; int SW = g_lw[L], SH = g_lh[L]; float sc = (float)g_W / SW;
    /* (each column's two source columns and their weight, once: the rows reuse them; integers within) */
    float* xs = malloc(sizeof(float) * (size_t)g_pw); int* xa = malloc(sizeof(int) * (size_t)g_pw * 3);
    if (!xs || !xa) { free(xs); free(xa); return; }
    for (int x = 0; x < g_pw; x++) {
        xs[x] = g_vx + (x + 0.5f - g_pw / 2.0f) * g_k;
        float u = xs[x] / sc - 0.5f; int u0 = (int)floorf(u);
        xa[3 * x] = (u0 < 0 ? 0 : u0 >= SW ? SW - 1 : u0) * 3; xa[3 * x + 1] = (u0 + 1 < 0 ? 0 : u0 + 1 >= SW ? SW - 1 : u0 + 1) * 3; xa[3 * x + 2] = (int)((u - u0) * 256);
    }
    int fog = g_worldmap_fog && g_seen;
    if (fog) { soften(); if (!g_soft) fog = 0; }
    for (int y = 0; y < g_ph; y++) {
        float my = g_vy + (y + 0.5f - g_ph / 2.0f) * g_k;
        float v = my / sc - 0.5f; int v0 = (int)floorf(v); int fv = (int)((v - v0) * 256);
        int va = v0 < 0 ? 0 : v0 >= SH ? SH - 1 : v0, vb = v0 + 1 < 0 ? 0 : v0 + 1 >= SH ? SH - 1 : v0 + 1;
        const uint8_t* ra = S + (size_t)va * SW * 3, *rb = S + (size_t)vb * SW * 3;
        uint8_t* o = g_out + (size_t)y * g_pw * 4;
        int row_out = my < 0 || my >= g_H;
        if (!fog && !row_out) {                                    /* (the common case, fast) */
            for (int x = 0; x < g_pw; x++, o += 4) {
                const uint8_t *p00 = ra + xa[3 * x], *p01 = ra + xa[3 * x + 1], *p10 = rb + xa[3 * x], *p11 = rb + xa[3 * x + 1];
                int fu = xa[3 * x + 2];
                if (xs[x] < 0 || xs[x] >= g_W) { o[0] = 18; o[1] = 47; o[2] = 79; o[3] = 255; continue; }
                for (int i = 0; i < 3; i++) {
                    int t = p00[i] * (256 - fu) + p01[i] * fu, bt = p10[i] * (256 - fu) + p11[i] * fu;
                    o[i] = (uint8_t)((t * (256 - fv) + bt * fv + 32768) >> 16);
                }
                o[3] = 255;
            }
            continue;
        }
        for (int x = 0; x < g_pw; x++, o += 4) {
            float mx = xs[x];
            const uint8_t *p00 = ra + xa[3 * x], *p01 = ra + xa[3 * x + 1], *p10 = rb + xa[3 * x], *p11 = rb + xa[3 * x + 1];
            float fu = xa[3 * x + 2] / 256.0f, fvf = fv / 256.0f;
            float c[3];
            for (int i = 0; i < 3; i++) c[i] = (p00[i] * (1 - fu) + p01[i] * fu) * (1 - fvf) + (p10[i] * (1 - fu) + p11[i] * fu) * fvf;
            if (mx < 0 || my < 0 || mx >= g_W || my >= g_H) { c[0] = 18; c[1] = 47; c[2] = 79; }   /* (past the picture: its deep sea) */
            else if (fog) {
                /* how much is seen around (softened cells, bilinear) */
                float cu = mx / g_ZC - 0.5f, cv = my / g_ZC - 0.5f; int cx = (int)floorf(cu), cy = (int)floorf(cv); float gu = cu - cx, gv = cv - cy, s = 0;
                for (int q = 0; q < 4; q++) {
                    int X = cx + (q & 1), Y = cy + (q >> 1);
                    if (X < 0) X = 0; if (Y < 0) Y = 0; if (X >= g_zw) X = g_zw - 1; if (Y >= g_zh) Y = g_zh - 1;
                    s += g_soft[(size_t)Y * g_zw + X] * ((q & 1) ? gu : 1 - gu) * ((q >> 1) ? gv : 1 - gv);
                }
                s = s * 1.6f - 0.3f;                                 /* (seen places fully clear, the edge still soft) */
                if (s < 1) {
                    if (s < 0) s = 0;
                    float cl = vnoise(mx / 90, my / 60) * 0.6f + vnoise(mx / 30, my / 22) * 0.4f;   /* clouds */
                    float grey = (c[0] * 0.3f + c[1] * 0.59f + c[2] * 0.11f) * 0.35f + 52 + cl * 34;
                    float f = (1 - s) * (0.78f + cl * 0.12f);
                    c[0] = c[0] * (1 - f) + grey * f; c[1] = c[1] * (1 - f) + (grey + 3) * f; c[2] = c[2] * (1 - f) + (grey + 10) * f;
                }
            }
            o[0] = (uint8_t)(c[0] + 0.5f); o[1] = (uint8_t)(c[1] + 0.5f); o[2] = (uint8_t)(c[2] + 0.5f); o[3] = 255;
        }
    }
    free(xs); free(xa);
}

static int seen_at(float mx, float my) {
    if (!g_worldmap_fog || !g_seen) return 1;
    int cx = (int)(mx / g_ZC), cy = (int)(my / g_ZC);
    if (cx < 0 || cy < 0 || cx >= g_zw || cy >= g_zh) return 0;
    return g_seen[(size_t)cy * g_zw + cx];
}

static float sx_of(float mx) { return (mx - g_vx) / g_k + g_pw / 2.0f; }
static float sy_of(float my) { return (my - g_vy) / g_k + g_ph / 2.0f; }

static uint32_t kind_rgb(const char* k) {
    if (!strcmp(k, "village")) return 0xF2C94C;
    if (!strcmp(k, "chateau")) return 0xE8875F;
    if (!strcmp(k, "donjon")) return 0x9B7BD6;
    if (!strcmp(k, "grotte")) return 0x5A4A3A;
    if (!strcmp(k, "maison")) return 0xD2A86E;
    return 0x6EB5E0;                                             /* lieu */
}

static const char* kind_name(const char* k, int l) {
    static const char* const N[7][NLANG] = {
        { "Town", "Village", "Dorf", "Villaggio", "Pueblo" }, { "Castle", "Ch\xC3\xA2teau", "Schloss", "Castello", "Castillo" },
        { "Dungeon", "Donjon", "Dungeon", "Dungeon", "Mazmorra" }, { "Cave", "Grotte", "H\xC3\xB6hle", "Grotta", "Cueva" },
        { "House", "Maison", "Haus", "Casa", "Casa" }, { "Well", "Puits", "Brunnen", "Pozzo", "Pozo" }, { "Place", "Lieu", "Ort", "Luogo", "Lugar" } };
    int i = !strcmp(k, "village") ? 0 : !strcmp(k, "chateau") ? 1 : !strcmp(k, "donjon") ? 2 : !strcmp(k, "grotte") ? 3 : !strcmp(k, "maison") ? 4 : !strcmp(k, "puits") ? 5 : 6;
    return N[i][l];
}

typedef struct { int what, i; float x, y; } Hit;                  /* what: 1 the hero, 2 a place, 3 a spot (i: spot * 8 + point), 4 a grotto, 5 the map followed, 6 its circle */
static Hit* g_hits; static int g_nhits, g_hits_cap;
static Hit g_hit;
static float g_tmc_x, g_tmc_y, g_tmc_r;                           /* (the map followed's circle, window pixels) */

/* the mark under the cursor as the destination (again: none); 0 if none there */
static int dest_from_hit(void) {
    int w = g_hit.what, i = g_hit.i, ok = 0;
    if (w != 2 && w != 3 && w != 4 && w != 5) return 0;
    if (g_dest.on && g_dest.what == w && g_dest.i == i) { g_dest.on = 0; return 1; }   /* (chosen again: no more) */
    memset(&g_dest, 0, sizeof g_dest);
    if (w == 2 && g_places[i].hasf) { Place* p = &g_places[i]; snprintf(g_dest.field, sizeof g_dest.field, "%.3s", p->field); g_dest.fx = p->fx; g_dest.fz = p->fz; g_dest.mx = (float)p->x; g_dest.my = (float)p->y; ok = 1; }
    else if (w == 3 && g_spots[i / 8].hasf) { Spot* p = &g_spots[i / 8]; int j = i % 8; snprintf(g_dest.field, sizeof g_dest.field, "%.3s", p->field); g_dest.fx = p->fx[j]; g_dest.fz = p->fz[j]; g_dest.mx = (float)p->x[j]; g_dest.my = (float)p->y[j]; ok = 1; }
    else if (w == 4 && g_grottos[i].hasf) { Grotto* p = &g_grottos[i]; snprintf(g_dest.field, sizeof g_dest.field, "%.3s", p->field); g_dest.fx = p->fx; g_dest.fz = p->fz; g_dest.mx = (float)p->x; g_dest.my = (float)p->y; ok = 1; }
    else if (w == 5) {                                            /* the treasure map's grotto: its way in */
        int f, found; float x, z;
        if (mapmarks_tmap(&f, &x, &z, &found) && found && f > 20000 && f < 20100) { snprintf(g_dest.field, sizeof g_dest.field, "F%02d", f - 20000); g_dest.fx = x; g_dest.fz = z; g_dest.mx = g_tm_x; g_dest.my = g_tm_y; ok = 1; }
    }
    if (!ok) return 0;                                            /* (a map made before: the marks' field places unknown) */
    g_dest.on = 1; g_dest.what = w; g_dest.i = i;
    return 1;
}

static const char* dest_name(int l) {
    static char b[96];
    if (!g_dest.on) return "";
    if (g_dest.what == 2) { Place* p = &g_places[g_dest.i]; return p->code[0] == 'H' ? kind_name(p->kind, l) : (p->name[l][0] ? p->name[l] : p->name[0]); }
    if (g_dest.what == 3) { Spot* p = &g_spots[g_dest.i / 8]; return p->name[l][0] ? p->name[l] : p->name[0]; }
    static const char* const G[NLANG] = { "Grotto no. %d", "Antre n\xC2\xB0%d", "Grotte Nr. %d", "Grotta n. %d", "Gruta n.\xC2\xBA %d" };
    static const char* const T[NLANG] = { "The treasure map's grotto", "L'antre de la carte au tr\xC3\xA9sor", "Die Grotte der Schatzkarte", "La grotta della mappa", "La gruta del mapa" };
    if (g_dest.what == 4) { snprintf(b, sizeof b, G[l], g_grottos[g_dest.i].id); return b; }
    return T[l];
}

/* for the guide (guide.c) */
int worldmap_destination(char* field, int n, float* fx, float* fz, float* mx, float* my, const char** name) {
    if (!g_dest.on) return 0;
    snprintf(field, (size_t)n, "%s", g_dest.field); *fx = g_dest.fx; *fz = g_dest.fz; *mx = g_dest.mx; *my = g_dest.my;
    if (name) *name = dest_name(lang());
    return 1;
}
void worldmap_clear_destination(void) { if (g_dest.on) { g_dest.on = 0; g_dirty = 1; } }
int worldmap_field_to_map(const char* field, float x, float z, float* mx, float* my) { ensure(); return g_ok && field_to_map(field, x, z, mx, my); }
int worldmap_hero(float* mx, float* my) { if (!g_hero_ok) return 0; *mx = g_hero_x; *my = g_hero_y; return 1; }

static void add_hit(int what, int i, float x, float y) {
    if (g_nhits == g_hits_cap) { int c = g_hits_cap ? g_hits_cap * 2 : 512; Hit* n = realloc(g_hits, sizeof(Hit) * (size_t)c); if (!n) return; g_hits = n; g_hits_cap = c; }
    g_hits[g_nhits++] = (Hit){ what, i, x, y };
}

static void outlined(JournalCanvas* c, float x, float y, float px, uint32_t rgb, const char* s) {
    float o = fmaxf(1.0f, px / 14);
    static const float D[4][2] = { { -1, 0 }, { 1, 0 }, { 0, -1 }, { 0, 1 } };
    for (int d = 0; d < 4; d++) journal_text(c, (int)lroundf(x + D[d][0] * o), (int)lroundf(y + D[d][1] * o), px, 0x101010, s);
    journal_text(c, (int)lroundf(x), (int)lroundf(y), px, rgb, s);
}

/* the base: what moves with the map (the marks, their names); the hits for the cursor */
static void draw_marks(JournalCanvas* c, float u) {
    int l = c->lang;
    g_nhits = 0; g_tmc_r = 0;
    /* the places */
    for (int i = 0; i < g_nplaces; i++) {
        Place* p = &g_places[i]; int r_ = kind_row(p->kind);
        if (r_ < 0 || !row_on(r_) || !seen_at((float)p->x, (float)p->y)) continue;   /* (the wells: the picture shows them) */
        float x = sx_of((float)p->x), y = sy_of((float)p->y);
        if (x < -40 || y < -40 || x > g_pw + 40 || y > g_ph + 40) continue;
        float r = (r_ == R_VILLAGE || r_ == R_CHATEAU ? 8.5f : 7.0f) * u;
        disc(x, y + 1.2f * u, r + 2.4f * u, 0x000000, 0.45f);
        disc(x, y, r + 1.8f * u, 0xF4F0E6, 1);
        disc(x, y, r, kind_rgb(p->kind), 1);
        add_hit(2, i, x, y);
    }
    /* the treasure maps' grottos */
    if (g_worldmap_grottos)
        for (int i = 0; i < g_ngrottos; i++) {
            Grotto* g = &g_grottos[i];
            if (!seen_at((float)g->x, (float)g->y)) continue;
            float x = sx_of((float)g->x), y = sy_of((float)g->y);
            if (x < -20 || y < -20 || x > g_pw + 20 || y > g_ph + 20) continue;
            float r = 5.5f * u, px[3] = { x - r, x + r, x }, py[3] = { y + r * 0.7f, y + r * 0.7f, y - r };
            float ox[3] = { px[0] - 1.6f * u, px[1] + 1.6f * u, px[2] }, oy[3] = { py[0] + 1.1f * u, py[1] + 1.1f * u, py[2] - 1.8f * u };
            poly(ox, oy, 3, 0x1A1208, 0.9f); poly(px, py, 3, 0xB0773A, 1);
            add_hit(4, i, x, y);
        }
    /* the gathering spots, over the places: a star for each of its places that sparkles (or will on coming
     * back); none once gathered; their states unknown yet (a field never walked): all, without the glint */
    if (row_on(R_SPOTS))
        for (int i = 0; i < g_nspots; i++) {
            Spot* s = &g_spots[i]; int known, m = spot_mask(i, &known);
            for (int j = 0; j < s->n; j++) {
                if (!((m >> j) & 1) || !seen_at((float)s->x[j], (float)s->y[j])) continue;
                float x = sx_of((float)s->x[j]), y = sy_of((float)s->y[j]);
                if (x < -20 || y < -20 || x > g_pw + 20 || y > g_ph + 20) continue;
                float r = (j ? 5.0f : 6.5f) * u * (g_k < 0.8f ? 1.3f : 1);
                star(x, y + 0.8f * u, r + 1.8f * u, 0x2A1E00, 0.85f); star(x, y, r, 0xFFD54A, 1);
                if (known) {                                     /* (its glint: it is there for sure) */
                    float a = r * 0.9f, t = fmaxf(1, 0.9f * u), gx = x + r * 0.75f, gy = y - r * 0.75f;
                    float px[4] = { gx - a * 0.5f, gx, gx + a * 0.5f, gx }, py[4] = { gy, gy - t, gy, gy + t };
                    float qx[4] = { gx - t, gx, gx + t, gx }, qy[4] = { gy, gy - a * 0.5f, gy, gy + a * 0.5f };
                    poly(px, py, 4, 0xFFFFFF, 0.95f); poly(qx, qy, 4, 0xFFFFFF, 0.95f);
                }
                add_hit(3, i * 8 + j, x, y);
            }
        }
    /* the treasure map followed: its grotto's way in, once found; before, the part of the world it is in */
    if (g_tm_on) {
        float x = sx_of(g_tm_x), y = sy_of(g_tm_y);
        if (g_tm_found) {
            float r = 9 * u, t = 2.6f * u;
            disc(x, y + 1.2f * u, r + 3.5f * u, 0x000000, 0.45f); disc(x, y, r + 2.5f * u, 0xF4F0E6, 1); disc(x, y, r, 0x7A1C14, 1);
            float ax[4] = { x - r * 0.62f - t * 0.5f, x - r * 0.62f + t * 0.5f, x + r * 0.62f + t * 0.5f, x + r * 0.62f - t * 0.5f }, ay[4] = { y - r * 0.62f, y - r * 0.62f, y + r * 0.62f, y + r * 0.62f };
            float bx[4] = { x + r * 0.62f - t * 0.5f, x + r * 0.62f + t * 0.5f, x - r * 0.62f + t * 0.5f, x - r * 0.62f - t * 0.5f };
            poly(ax, ay, 4, 0xFFD54A, 1); poly(bx, ay, 4, 0xFFD54A, 1);
            add_hit(5, 0, x, y);
        } else {
            /* (a circle that holds it, not centred on it: a hint, not the answer) */
            uint32_t h = (uint32_t)(g_tm_x * 7) * 2654435761u ^ (uint32_t)(g_tm_y * 13) * 40503u;
            float R = 230 / g_k, ang = (h % 628) / 100.0f, off = R * 0.55f * ((h >> 10) % 100) / 100.0f;
            float cx = x + cosf(ang) * off, cy = y + sinf(ang) * off * 0.8f;
            for (int k = 0; k < 48; k += 2) {                      /* dashed */
                float a0 = k * 6.2831853f / 48, a1 = (k + 1) * 6.2831853f / 48;
                for (float a = a0; a < a1; a += 0.01f) disc(cx + cosf(a) * R, cy + sinf(a) * R * 0.8f, 1.6f * u, 0xF4D26A, 0.9f);
            }
            g_tmc_x = cx; g_tmc_y = cy; g_tmc_r = R;
        }
    }
    /* the names, close enough */
    if (g_k < 1.6f)
        for (int i = 0; i < g_nplaces; i++) {
            Place* p = &g_places[i]; int r_ = kind_row(p->kind);
            if (r_ < 0 || !row_on(r_) || (r_ != R_VILLAGE && r_ != R_CHATEAU && g_k > 0.9f) || !seen_at((float)p->x, (float)p->y)) continue;
            const char* n = p->name[l][0] ? p->name[l] : p->name[0];
            if (p->code[0] == 'H') continue;                         /* (a house, a cave: its region's name, not its own: on the card only) */
            float px = 15 * u, x = sx_of((float)p->x), y = sy_of((float)p->y);
            if (x < -200 || y < -40 || x > g_pw + 200 || y > g_ph + 40) continue;
            outlined(c, x - journal_text_width(px, n) / 2.0f, y + 11 * u, px, 0xF4F0E6, n);
        }
    /* the destination: a line from the hero (dashes), a flag */
    if (g_dest.on) {
        float x = sx_of(g_dest.mx), y = sy_of(g_dest.my);
        if (g_hero_ok) {
            float hx = sx_of(g_hero_x), hy = sy_of(g_hero_y), d = hypotf(x - hx, y - hy), st = 10 * u;
            for (float t = 0; t < d; t += st * 2) {
                float a = t / d, b = fminf(t + st, d) / d;
                for (float q = a; q <= b; q += 1.0f / fmaxf(d, 1)) disc(hx + (x - hx) * q, hy + (y - hy) * q, 1.7f * u, 0xF2C94C, 0.9f);
            }
        }
        float pole[4] = { x - 1.2f * u, x + 1.2f * u, x + 1.2f * u, x - 1.2f * u }, py[4] = { y - 26 * u, y - 26 * u, y, y };
        poly(pole, py, 4, 0x2A2A2A, 1);
        float fx[3] = { x + 1.2f * u, x + 18 * u, x + 1.2f * u }, fy[3] = { y - 26 * u, y - 20 * u, y - 14 * u };
        poly(fx, fy, 3, 0xD8342C, 1);
        disc(x, y, 3 * u, 0x2A2A2A, 1);
    }
    /* the hero: a blue mark in a white ring, a gold edge */
    if (g_hero_ok) {
        float x = sx_of(g_hero_x), y = sy_of(g_hero_y), r = 7.5f * u;
        disc(x, y + 1.5f * u, r + 4.5f * u, 0x000000, 0.4f);
        disc(x, y, r + 4 * u, 0xE8B84A, 1); disc(x, y, r + 2.2f * u, 0xFFFFFF, 1); disc(x, y, r, 0x2D7FE0, 1);
        float px[3] = { x, x - r * 0.55f, x + r * 0.55f }, py[3] = { y - r * 0.6f, y + r * 0.45f, y + r * 0.45f };
        poly(px, py, 3, 0xFFFFFF, 0.95f);
        add_hit(1, 0, x, y);
    }
}

/* a window of our style: grey, see-through, a thin light frame */
static void panel(JournalCanvas* c, float x, float y, float w, float h, float u) {
    journal_box(c, (int)x, (int)y, (int)w, (int)h, 0x1C1E22, 0.82f);
    float t = fmaxf(1, 1.5f * u);
    journal_box(c, (int)x, (int)y, (int)w, (int)t, 0xB8B8B8, 0.9f); journal_box(c, (int)x, (int)(y + h - t), (int)w, (int)t, 0xB8B8B8, 0.9f);
    journal_box(c, (int)x, (int)y, (int)t, (int)h, 0xB8B8B8, 0.9f); journal_box(c, (int)(x + w - t), (int)y, (int)t, (int)h, 0xB8B8B8, 0.9f);
}

/* a check box of our style: a dark square, a light frame; ticked, gold with a dark tick */
static void tick_line(float x0, float y0, float x1, float y1, float t, uint32_t rgb) {
    float dx = x1 - x0, dy = y1 - y0, L = hypotf(dx, dy); if (L <= 0) return;
    float nx = -dy / L * t / 2, ny = dx / L * t / 2, ex = dx / L * t / 2, ey = dy / L * t / 2;
    float px[4] = { x0 + nx - ex, x1 + nx + ex, x1 - nx + ex, x0 - nx - ex }, py[4] = { y0 + ny - ey, y1 + ny + ey, y1 - ny + ey, y0 - ny - ey };
    poly(px, py, 4, rgb, 1);
}
static void check_box(JournalCanvas* c, float x, float y, float s, int on, int sel, float u) {
    float t = fmaxf(1, 2 * u);
    journal_box(c, (int)x, (int)y, (int)s, (int)s, on ? 0xD9A83A : 0x15171B, on ? 1 : 0.85f);
    uint32_t e = sel ? 0xF2C94C : on ? 0xF2D27A : 0xB8B8B8;
    journal_box(c, (int)x, (int)y, (int)s, (int)t, e, 1); journal_box(c, (int)x, (int)(y + s - t), (int)s, (int)t, e, 1);
    journal_box(c, (int)x, (int)y, (int)t, (int)s, e, 1); journal_box(c, (int)(x + s - t), (int)y, (int)t, (int)s, e, 1);
    if (on) {
        float w = fmaxf(2, 3.2f * u);
        tick_line(x + s * 0.22f, y + s * 0.52f, x + s * 0.42f, y + s * 0.72f, w, 0x1C1E22);
        tick_line(x + s * 0.42f, y + s * 0.72f, x + s * 0.79f, y + s * 0.28f, w, 0x1C1E22);
    }
}

static const char* zone_name(int z, int l) {
    if (z < 1 || z > g_nzones) return "";
    return g_zones[z - 1].name[l][0] ? g_zones[z - 1].name[l] : g_zones[z - 1].name[0];
}

static const char* const ROWNAME[R_N][NLANG] = {
    { "Towns and villages", "Villes et villages", "St\xC3\xA4""dte und D\xC3\xB6rfer", "Citt\xC3\xA0 e villaggi", "Ciudades y pueblos" },
    { "Castles", "Ch\xC3\xA2teaux", "Schl\xC3\xB6sser", "Castelli", "Castillos" },
    { "Dungeons", "Donjons", "Dungeons", "Dungeon", "Mazmorras" },
    { "Places", "Lieux", "Orte", "Luoghi", "Lugares" },
    { "Caves", "Grottes", "H\xC3\xB6hlen", "Grotte", "Cuevas" },
    { "Lone houses", "Maisons isol\xC3\xA9""es", "Einzelne H\xC3\xA4user", "Case isolate", "Casas aisladas" },
    { "Gathering spots", "Points de r\xC3\xA9""colte", "Sammelstellen", "Punti di raccolta", "Puntos de recolecci\xC3\xB3n" },
    { "Treasure map grottos", "Antres des cartes au tr\xC3\xA9sor", "Schatzkarten-Grotten", "Grotte delle mappe", "Grutas de los mapas" },
    { "Fog over the unseen", "Brouillard sur l'inexplor\xC3\xA9", "Nebel \xC3\xBC""ber Unerforschtem", "Nebbia sull'inesplorato", "Niebla sobre lo inexplorado" },
    { "Hide the windows", "Masquer l'interface", "Fenster ausblenden", "Nascondi l'interfaccia", "Ocultar la interfaz" } };
static uint32_t row_rgb(int r) {
    static const uint32_t C[R_N] = { 0xF2C94C, 0xE8875F, 0x9B7BD6, 0x6EB5E0, 0x5A4A3A, 0xD2A86E, 0xFFD54A, 0xB0773A, 0x8A93A6, 0x8A93A6 };
    return C[r];
}

/* over the map: the region under the cursor, the bars, the panel, the card */
static void draw_overlay(JournalCanvas* c, float u) {
    int l = c->lang;
    float tx = cur_x(), ty = cur_y();
    float mx = g_vx + (tx - g_pw / 2.0f) * g_k, my = g_vy + (ty - g_ph / 2.0f) * g_k;
    int pr = g_mouse_live ? panel_row_at(tx, ty) : -1;
    int over_panel = g_mouse_live && tx >= g_pan_x && tx <= g_pan_x + g_pan_w && ty >= g_pan_y && g_pan_w > 0;
    int zh = over_panel ? 0 : (seen_at(mx, my) ? zone_at(mx, my) : 0);
    /* the region under the cursor: lighter, a gold edge */
    if (zh) {
        float k = g_k / g_ZC, ox = (g_vx - g_pw / 2.0f * g_k) / g_ZC;
        int* cxs = malloc(sizeof(int) * (size_t)(g_pw + 1));
        if (cxs) {
            for (int x = 0; x <= g_pw; x++) { int cx = (int)floorf(ox + (x + 0.5f) * k); cxs[x] = cx < 0 || cx >= g_zw ? -1 : cx; }
            int prev_cy = -2, ew = (int)fmaxf(2, 2.5f * u); const uint8_t* rowp = NULL; const uint8_t* rowb = NULL;
            for (int y = 0; y < g_ph; y++) {
                int cy = (int)floorf((g_vy + (y + 0.5f - g_ph / 2.0f) * g_k) / g_ZC), cyb = (int)floorf((g_vy + (y + 0.5f + ew - g_ph / 2.0f) * g_k) / g_ZC);
                rowp = cy >= 0 && cy < g_zh ? g_zone + (size_t)cy * g_zw : NULL;
                rowb = cyb >= 0 && cyb < g_zh ? g_zone + (size_t)cyb * g_zw : NULL;
                (void)prev_cy;
                uint8_t* o = g_out + (size_t)y * g_pw * 4;
                for (int x = 0; x < g_pw; x++, o += 4) {
                    int in = rowp && cxs[x] >= 0 && rowp[cxs[x]] == zh;
                    int xr = x + ew < g_pw ? x + ew : g_pw - 1;
                    int edge = in != (rowp && cxs[xr] >= 0 && rowp[cxs[xr]] == zh) ||
                               in != (rowb && cxs[x] >= 0 && rowb[cxs[x]] == zh);
                    if (edge) { o[0] = 0xF2; o[1] = 0xC9; o[2] = 0x4C; }
                    else if (in) { o[0] = (uint8_t)(o[0] + (255 - o[0]) / 6); o[1] = (uint8_t)(o[1] + (255 - o[1]) / 6); o[2] = (uint8_t)(o[2] + (255 - o[2]) / 7); }
                }
            }
            free(cxs);
        }
    }
    if (g_worldmap_noui) {                                        /* the windows hidden: only a button to bring them back */
        float bs = 46 * u, bx = g_pw - 20 * u - bs, by = 18 * u;
        g_ui_bx = bx; g_ui_by = by; g_ui_bs = bs; g_pan_w = 0;
        int sel = g_mouse_live && tx >= bx && tx <= bx + bs && ty >= by && ty <= by + bs;
        panel(c, bx, by, bs, bs, u);
        if (sel) journal_box(c, (int)(bx + 2 * u), (int)(by + 2 * u), (int)(bs - 4 * u), (int)(bs - 4 * u), 0xF2C94C, 0.18f);
        float w = fmaxf(2, 3.2f * u), m = bx + bs / 2, n = by + bs / 2;   /* a chevron, to the left: the panel comes back */
        tick_line(m + 6 * u, n - 10 * u, m - 5 * u, n, w, 0xF2C94C); tick_line(m - 5 * u, n, m + 6 * u, n + 10 * u, w, 0xF2C94C);
        if (!g_mouse_live) {
            float cx = g_pw / 2.0f, cy = g_ph / 2.0f, a = 9 * u, t = fmaxf(1, 1.6f * u);
            journal_box(c, (int)(cx - a), (int)(cy - t / 2), (int)(a * 2), (int)t, 0xF4F0E6, 0.9f);
            journal_box(c, (int)(cx - t / 2), (int)(cy - a), (int)t, (int)(a * 2), 0xF4F0E6, 0.9f);
        }
        memset(&g_hit, 0, sizeof g_hit);
        return;
    }
    /* the title's bar, top */
    static const char* const TITLE[NLANG] = { "World Map", "Carte du monde", "Weltkarte", "Mappa del mondo", "Mapa del mundo" };
    float bh = 64 * u, tp = 32 * u;
    panel(c, 20 * u, 18 * u, g_pw - 40 * u, bh, u);
    float x = 44 * u;
    journal_text(c, (int)x, (int)(18 * u + (bh - tp * 1.15f) / 2), tp, 0xF4F0E6, TITLE[l]); x += journal_text_width(tp, TITLE[l]) + 18 * u;
    const char* region = over_panel ? "" : (seen_at(mx, my) ? zone_name(zone_at(mx, my), l) : "?");
    if (!region[0] && !over_panel) { static const char* const SEA[NLANG] = { "Ocean", "Oc\xC3\xA9""an", "Ozean", "Oceano", "Oc\xC3\xA9""ano" }; region = SEA[l]; }
    if (region[0]) {
        journal_text(c, (int)x, (int)(18 * u + (bh - tp * 1.15f) / 2), tp, 0xB8B8B8, "\xE2\x80\xBA"); x += journal_text_width(tp, "\xE2\x80\xBA") + 18 * u;
        journal_text(c, (int)x, (int)(18 * u + (bh - tp * 1.15f) / 2), tp, 0xF2C94C, region);
    }
    if (g_dest.on) {                                              /* (the destination, at the bar's right) */
        static const char* const DEST[NLANG] = { "Destination: ", "Destination : ", "Ziel: ", "Destinazione: ", "Destino: " };
        char b[160]; snprintf(b, sizeof b, "%s%s", DEST[l], dest_name(l));
        float dp = 23 * u, dw = journal_text_width(dp, b);
        journal_text(c, (int)(g_pw - 44 * u - dw), (int)(18 * u + (bh - dp * 1.15f) / 2), dp, 0xF4F0E6, b);
    }
    /* the panel, right: what is shown; what can be gathered in the region */
    static const char* const SHOW[NLANG] = { "Show", "Afficher", "Anzeigen", "Mostra", "Mostrar" };
    static const char* const HARV[NLANG] = { "To gather in the region", "\xC3\x80 r\xC3\xA9""colter dans la zone", "In der Region zu sammeln", "Da raccogliere nella zona", "Para recoger en la zona" };
    static const char* const NONE[NLANG] = { "Nothing to gather here.", "Rien \xC3\xA0 r\xC3\xA9""colter ici.", "Hier gibt es nichts zu sammeln.", "Niente da raccogliere qui.", "Nada que recoger aqu\xC3\xAD." };
    static const char* const READY[NLANG] = { "ready", "pr\xC3\xAAt", "bereit", "pronto", "listo" };
    static const char* const GONE[NLANG] = { "gathered", "r\xC3\xA9""colt\xC3\xA9", "gesammelt", "raccolto", "recogido" };
    float pw = 340 * u, px0 = g_pw - 20 * u - pw, py0 = 18 * u + bh + 16 * u, rh = 38 * u;
    int zl = zh ? zh : (g_mouse_live ? 0 : zone_at(g_vx, g_vy));
    int list[12], nl = 0;
    if (zl >= 1 && zl <= g_nzones && row_on(R_SPOTS)) {
        const char* fs = g_zones[zl - 1].fs;
        for (int i = 0; i < g_nspots && nl < 12; i++) {
            char f3[4]; snprintf(f3, sizeof f3, "%.3s", g_spots[i].field);
            if (strstr(fs, f3)) list[nl++] = i;
        }
    }
    float ph = 56 * u + R_N * rh + 20 * u + 48 * u + (nl ? nl * 34 * u : 34 * u) + 18 * u;
    if (py0 + ph > g_ph - 80 * u) ph = g_ph - 80 * u - py0;
    panel(c, px0, py0, pw, ph, u);
    g_pan_x = px0; g_pan_y = py0; g_pan_w = pw;
    float y = py0 + 14 * u;
    journal_text(c, (int)(px0 + 18 * u), (int)y, 24 * u, 0xF2C94C, SHOW[l]);
    journal_box(c, (int)(px0 + 18 * u), (int)(y + 32 * u), (int)(journal_text_width(24 * u, SHOW[l])), (int)fmaxf(1, 2 * u), 0xF2C94C, 1);
    y += 48 * u; g_row_y0 = y; g_row_h = rh;
    for (int r = 0; r < R_N; r++, y += rh) {
        int sel = r == g_focus || r == pr, on = row_on(r);
        if (sel) journal_box(c, (int)(px0 + 8 * u), (int)y, (int)(pw - 16 * u), (int)rh, 0xF2C94C, 0.14f);
        if (r >= R_GROTTOS) journal_box(c, (int)(px0 + 14 * u), (int)y, (int)(pw - 28 * u), (int)fmaxf(1, u), 0xB8B8B8, 0.35f);   /* (the map's own options, apart) */
        float cs = 24 * u;
        check_box(c, px0 + 18 * u, y + (rh - cs) / 2, cs, on, sel, u);
        if (r < R_GROTTOS) { disc(px0 + 60 * u, y + rh / 2, 7 * u, 0xF4F0E6, 1); disc(px0 + 60 * u, y + rh / 2, 5.5f * u, row_rgb(r), 1); }
        journal_text(c, (int)(px0 + (r < R_GROTTOS ? 76 : 54) * u), (int)(y + rh / 2 - 13 * u), 21 * u, sel ? 0xF2C94C : 0xE8E8E8, ROWNAME[r][l]);
    }
    y += 14 * u;
    if (y + 40 * u < py0 + ph) {
        journal_text(c, (int)(px0 + 18 * u), (int)y, 22 * u, 0xF4F0E6, HARV[l]); y += 38 * u;
        if (!nl) journal_text(c, (int)(px0 + 18 * u), (int)y, 19 * u, 0x9A9A9A, NONE[l]);
        for (int k = 0; k < nl && y + 30 * u < py0 + ph; k++, y += 34 * u) {
            Spot* s = &g_spots[list[k]]; int known, m = spot_mask(list[k], &known);
            const Pic* ic = icon(s->item);
            if (ic) blit(ic, px0 + 18 * u, y, 28 * u, 28 * u, 1);
            const char* nm = s->name[l][0] ? s->name[l] : s->name[0];
            journal_text(c, (int)(px0 + 54 * u), (int)(y + 2 * u), 19 * u, m ? 0xE8E8E8 : 0x8A8A8A, nm);
            const char* st = !known ? "?" : m ? READY[l] : GONE[l];
            journal_text(c, (int)(px0 + pw - 18 * u - journal_text_width(17 * u, st)), (int)(y + 4 * u), 17 * u, !known ? 0x9A9A9A : m ? 0xF2C94C : 0x8A8A8A, st);
        }
    }
    /* the keys, bottom: the player's own (keybar.c's picture), the mouse's at the right */
    static const char* const MOUSE[NLANG] = { "Mouse: click a region to zoom in, right click to come back, wheel to zoom",
        "Souris : clic sur une zone pour l'agrandir, clic droit pour revenir, molette pour zoomer",
        "Maus: Klick auf eine Region zum Vergr\xC3\xB6\xC3\x9F""ern, Rechtsklick zur\xC3\xBC""ck, Mausrad zum Zoomen",
        "Mouse: clic su una zona per ingrandirla, clic destro per tornare, rotella per lo zoom",
        "Rat\xC3\xB3n: clic en una zona para ampliarla, clic derecho para volver, rueda para el zoom" };
    float kb = 56 * u, ky = g_ph - 18 * u - kb, gx = 36 * u;
    panel(c, 20 * u, ky, g_pw - 40 * u, kb, u);
    if (g_kb && g_kbw > 0 && g_kbh > 0) {
        int X0 = (int)gx, Y0 = (int)(ky + (kb - g_kbh) / 2);
        for (int yy = 0; yy < g_kbh; yy++) {
            int Y = Y0 + yy; if (Y < 0 || Y >= g_ph) continue;
            for (int xx = 0; xx < g_kbw; xx++) {
                int X = X0 + xx; if (X < 0 || X >= g_pw) continue;
                const uint8_t* p = g_kb + ((size_t)yy * g_kbw + xx) * 4; if (!p[3]) continue;
                uint8_t* o = g_out + ((size_t)Y * g_pw + X) * 4; int ia = 255 - p[3];
                for (int k = 0; k < 3; k++) o[k] = (uint8_t)(p[k] + o[k] * ia / 255);
            }
        }
        gx += g_kbw + 30 * u;
    }
    if (!g_keys_pad) {
        float mp = 17 * u, mw = journal_text_width(mp, MOUSE[l]);
        if (gx + mw < g_pw - 40 * u) journal_text(c, (int)(g_pw - 40 * u - mw), (int)(ky + (kb - mp * 1.15f) / 2), mp, 0xB8B8B8, MOUSE[l]);
    }
    /* the cursor's middle, when not the mouse (a stick, keys) */
    if (!g_mouse_live && g_focus < 0) {
        float cx = g_pw / 2.0f, cy = g_ph / 2.0f, a = 9 * u, t = fmaxf(1, 1.6f * u);
        journal_box(c, (int)(cx - a), (int)(cy - t / 2), (int)(a * 2), (int)t, 0xF4F0E6, 0.9f);
        journal_box(c, (int)(cx - t / 2), (int)(cy - a), (int)t, (int)(a * 2), 0xF4F0E6, 0.9f);
    }
    /* what is under it: a card beside it */
    memset(&g_hit, 0, sizeof g_hit);
    if (!over_panel && g_focus < 0) {
        float best = 18 * u;
        for (int i = 0; i < g_nhits; i++) { float d = hypotf(g_hits[i].x - tx, g_hits[i].y - ty); if (d < best) { best = d; g_hit = g_hits[i]; } }
        if (!g_hit.what && g_tmc_r > 0 && hypotf(g_tmc_x - tx, (g_tmc_y - ty) / 0.8f) < g_tmc_r) { g_hit.what = 6; g_hit.x = tx; g_hit.y = ty; }
    }
    if (!g_hit.what) return;
    static const char* const HERE[NLANG] = { "You are here", "Vous \xC3\xAAtes ici", "Ihr seid hier", "Sei qui", "Est\xC3\xA1s aqu\xC3\xAD" };
    static const char* const GATHER[NLANG] = { "Gathering spot", "Point de r\xC3\xA9""colte", "Sammelstelle", "Punto di raccolta", "Punto de recolecci\xC3\xB3n" };
    static const char* const READY2[NLANG] = { "Ready to gather", "Pr\xC3\xAAt \xC3\xA0 r\xC3\xA9""colter", "Bereit zum Sammeln", "Pronto da raccogliere", "Listo para recoger" };
    static const char* const TMF[NLANG] = { "Treasure map followed: its grotto", "Carte au tr\xC3\xA9sor suivie : son antre", "Verfolgte Schatzkarte: ihre Grotte", "Mappa seguita: la sua grotta", "Mapa seguido: su gruta" };
    static const char* const TMZ[NLANG] = { "Treasure map followed", "Carte au tr\xC3\xA9sor suivie", "Verfolgte Schatzkarte", "Mappa del tesoro seguita", "Mapa del tesoro seguido" };
    static const char* const TMZ2[NLANG] = { "Its grotto is somewhere in this circle", "Son antre est quelque part dans ce cercle", "Ihre Grotte liegt irgendwo in diesem Kreis", "La sua grotta \xC3\xA8 in questo cerchio", "Su gruta est\xC3\xA1 en este c\xC3\xADrculo" };
    static const char* const GROT[NLANG] = { "Treasure map grotto no. %d", "Antre de carte au tr\xC3\xA9sor n\xC2\xB0%d", "Schatzkarten-Grotte Nr. %d", "Grotta della mappa n. %d", "Gruta del mapa n.\xC2\xBA %d" };
    char t1[96] = "", t2[96] = ""; const Pic* pic = NULL; float pics = 0;
    if (g_hit.what == 1) { snprintf(t1, sizeof t1, "%s", HERE[l]); snprintf(t2, sizeof t2, "%s", zone_name(zone_at(g_hero_x, g_hero_y), l)); }
    else if (g_hit.what == 2) {
        Place* p = &g_places[g_hit.i];
        snprintf(t1, sizeof t1, "%s", p->name[l][0] ? p->name[l] : p->name[0]);
        snprintf(t2, sizeof t2, "%s", kind_name(p->kind, l));
        if (p->code[0] == 'H') snprintf(t1, sizeof t1, "%s", kind_name(p->kind, l)), snprintf(t2, sizeof t2, "%s", p->name[l]);
        pic = medal(p->code); pics = 120 * u;
    } else if (g_hit.what == 3) {
        Spot* s = &g_spots[g_hit.i / 8]; int known;
        spot_mask(g_hit.i / 8, &known);
        snprintf(t1, sizeof t1, "%s", s->name[l][0] ? s->name[l] : s->name[0]);
        snprintf(t2, sizeof t2, "%s", known ? READY2[l] : GATHER[l]);
        pic = icon(s->item); pics = 48 * u;
    } else if (g_hit.what == 5) { snprintf(t1, sizeof t1, "%s", TMF[l]); snprintf(t2, sizeof t2, "%s", zone_name(zone_at(g_tm_x, g_tm_y), l)); }
    else if (g_hit.what == 6) { snprintf(t1, sizeof t1, "%s", TMZ[l]); snprintf(t2, sizeof t2, "%s", TMZ2[l]); }
    else { Grotto* g = &g_grottos[g_hit.i]; snprintf(t1, sizeof t1, GROT[l], g->id); snprintf(t2, sizeof t2, "%s", zone_name(zone_at((float)g->x, (float)g->y), l)); }
    float p1 = 24 * u, p2 = 19 * u, pad = 16 * u;
    float tw = fmaxf(journal_text_width(p1, t1), journal_text_width(p2, t2));
    float bw = tw + pad * 2 + (pic ? pics + pad : 0), bh2 = fmaxf(76 * u, pic ? pics + pad * 2 : 0);
    float bx = g_hit.x + 22 * u, by = g_hit.y - bh2 / 2;
    if (bx + bw > g_pan_x - 10 * u) bx = g_hit.x - 22 * u - bw;
    if (by < 90 * u) by = 90 * u; if (by + bh2 > g_ph - 80 * u) by = g_ph - 80 * u - bh2;
    panel(c, bx, by, bw, bh2, u);
    x = bx + pad;
    if (pic) { blit(pic, x, by + (bh2 - pics) / 2, pics, pics, 1); x += pics + pad; }
    journal_text(c, (int)x, (int)(by + bh2 / 2 - 30 * u), p1, 0xF2C94C, t1);
    journal_text(c, (int)x, (int)(by + bh2 / 2 + 5 * u), p2, 0xD8D8D8, t2);
}

static uint8_t* g_base; static size_t g_base_n;

const uint8_t* worldmap_picture(int w, int h, int* changed) {
    *changed = 0;
    if (!g_open || w <= 0 || h <= 0 || !g_nlv) return NULL;
    if (w != g_pw || h != g_ph || !g_out) {
        free(g_out); g_out = malloc((size_t)w * h * 4);
        if (!g_out) { g_pw = g_ph = 0; return NULL; }
        int first = !g_pw; g_pw = w; g_ph = h; g_dirty = 1;
        if (first && g_k > 1e8f) g_k = k_fit(w, h);
        clamp_view();
    }
    if (!g_dirty && !g_overlay_dirty) return g_out;
    float u = h / 1080.0f; if (u < 0.6f) u = 0.6f;
    JournalCanvas c = { g_out, w, h, 1, 0, 0, 0, 0, w, h, lang() };
    size_t n = (size_t)w * h * 4;
    if (g_dirty || !g_base || g_base_n != n) {                    /* the map and its marks */
        g_dirty = 0;
        draw_world();
        g_t = g_out; g_tw = w; g_th = h;
        draw_marks(&c, u);
        if (g_base_n != n) { free(g_base); g_base = malloc(n); g_base_n = g_base ? n : 0; }
        if (g_base) memcpy(g_base, g_out, n);
    } else if (g_base) memcpy(g_out, g_base, n);
    g_overlay_dirty = 0; *changed = 1;
    g_t = g_out; g_tw = w; g_th = h;
    draw_overlay(&c, u);
    return g_out;
}
