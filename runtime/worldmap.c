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
typedef struct { char kind[12], code[8], field[8]; int x, y; char name[NLANG][48]; } Place;
typedef struct { int num, item, n; char field[8]; int x[8], y[8]; char name[NLANG][40]; } Spot;
typedef struct { int id, x, y; char field[8]; } Grotto;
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
int g_worldmap_fog = 0, g_worldmap_grottos = 0;                  /* settings.ini worldmap_fog, worldmap_grottos (off by default) */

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
        } else if (n >= 5 + NLANG && !strcmp(f[0], "spot")) {
            GROW(g_spots, g_nspots); Spot* s = &g_spots[g_nspots++]; memset(s, 0, sizeof *s);
            s->num = atoi(f[1]); s->item = atoi(f[2]); snprintf(s->field, sizeof s->field, "%s", f[3]);
            for (char* q = f[4]; q && *q && s->n < 8; ) {
                int a, b; if (sscanf(q, "%d,%d", &a, &b) == 2) { s->x[s->n] = a; s->y[s->n] = b; s->n++; }
                q = strchr(q, ' '); if (q) q++;
            }
            for (int l = 0; l < NLANG; l++) snprintf(s->name[l], sizeof s->name[l], "%s", f[5 + l]);
        } else if (n >= 5 && !strcmp(f[0], "grotto")) {
            GROW(g_grottos, g_ngrottos); Grotto* g = &g_grottos[g_ngrottos++];
            g->id = atoi(f[1]); snprintf(g->field, sizeof g->field, "%s", f[2]); g->x = atoi(f[3]); g->y = atoi(f[4]);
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

void worldmap_toggle(void) {
    ensure();
    if (!g_ok && !g_open) return;
    if (g_open) { g_open = 0; seen_save(); g_dirty = 1; return; }
    if (!load_picture()) return;
    g_open = 1; g_dirty = 1; g_mouse_live = 0; g_drag = 0;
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

int worldmap_input(int k) {
    if (!g_open) return 0;
    switch (k) {
    case WM_CLOSE: worldmap_toggle(); return 1;
    case WM_FOG: g_worldmap_fog = !g_worldmap_fog; break;
    case WM_GROTTOS: g_worldmap_grottos = !g_worldmap_grottos; break;
    case WM_HERO: if (g_hero_ok) { g_vx = g_hero_x; g_vy = g_hero_y; clamp_view(); } break;
    case WM_ZOOM_IN: zoom_at(g_mouse_live ? g_mx : g_pw / 2.0f, g_mouse_live ? g_my : g_ph / 2.0f, 0.8f); break;
    case WM_ZOOM_OUT: zoom_at(g_mouse_live ? g_mx : g_pw / 2.0f, g_mouse_live ? g_my : g_ph / 2.0f, 1.25f); break;
    case WM_OK: zoom_at(g_mouse_live ? g_mx : g_pw / 2.0f, g_mouse_live ? g_my : g_ph / 2.0f, 0.6f); break;
    default: return 0;
    }
    g_dirty = 1;
    return 1;
}

void worldmap_move(float dx, float dy, float zoom, float dt) {
    if (!g_open || !g_pw) return;
    if (dx || dy) {
        float sp = g_ph * 0.9f * dt;                             /* most of the window in a second, whatever the zoom */
        g_vx += dx * sp * g_k; g_vy += dy * sp * g_k; g_mouse_live = 0;
        clamp_view(); g_dirty = 1;
    }
    if (zoom) zoom_at(g_pw / 2.0f, g_ph / 2.0f, powf(2.0f, zoom * dt * 1.6f));
}

void worldmap_mouse(float x, float y, int left) {
    if (!g_open) return;
    if (left && g_drag) { g_vx -= (x - g_drag_x) * g_k; g_vy -= (y - g_drag_y) * g_k; clamp_view(); g_dirty = 1; }
    g_drag = left; g_drag_x = x; g_drag_y = y;
    if (x != g_mx || y != g_my) { g_mx = x; g_my = y; g_mouse_live = 1; g_dirty = 1; }
}

void worldmap_wheel(float x, float y, float steps) {
    if (!g_open || !steps) return;
    g_mx = x; g_my = y; g_mouse_live = 1;
    zoom_at(x, y, powf(0.8f, steps));
}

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

static void star(float cx, float cy, float r, uint32_t rgb, float a) {
    float px[10], py[10];
    for (int i = 0; i < 10; i++) {
        float ang = -1.5707963f + i * 0.6283185f, rr = (i & 1) ? r * 0.45f : r;
        px[i] = cx + cosf(ang) * rr; py[i] = cy + sinf(ang) * rr;
    }
    poly(px, py, 10, rgb, a);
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
    float* xs = malloc(sizeof(float) * (size_t)g_pw);
    if (!xs) return;
    for (int x = 0; x < g_pw; x++) xs[x] = g_vx + (x + 0.5f - g_pw / 2.0f) * g_k;
    int fog = g_worldmap_fog && g_seen;
    if (fog) { soften(); if (!g_soft) fog = 0; }
    for (int y = 0; y < g_ph; y++) {
        float my = g_vy + (y + 0.5f - g_ph / 2.0f) * g_k;
        float v = my / sc - 0.5f; int v0 = (int)floorf(v); float fv = v - v0;
        int va = v0 < 0 ? 0 : v0 >= SH ? SH - 1 : v0, vb = v0 + 1 < 0 ? 0 : v0 + 1 >= SH ? SH - 1 : v0 + 1;
        uint8_t* o = g_out + (size_t)y * g_pw * 4;
        for (int x = 0; x < g_pw; x++, o += 4) {
            float mx = xs[x], u = mx / sc - 0.5f; int u0 = (int)floorf(u); float fu = u - u0;
            int ua = u0 < 0 ? 0 : u0 >= SW ? SW - 1 : u0, ub = u0 + 1 < 0 ? 0 : u0 + 1 >= SW ? SW - 1 : u0 + 1;
            const uint8_t *p00 = S + ((size_t)va * SW + ua) * 3, *p01 = S + ((size_t)va * SW + ub) * 3,
                          *p10 = S + ((size_t)vb * SW + ua) * 3, *p11 = S + ((size_t)vb * SW + ub) * 3;
            float c[3];
            for (int i = 0; i < 3; i++) c[i] = (p00[i] * (1 - fu) + p01[i] * fu) * (1 - fv) + (p10[i] * (1 - fu) + p11[i] * fu) * fv;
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
    free(xs);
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

typedef struct { int what, i; float x, y; } Hit;                  /* what: 1 the hero, 2 a place, 3 a spot (i, point), 4 a grotto */
static Hit g_hit;

static void outlined(JournalCanvas* c, float x, float y, float px, uint32_t rgb, const char* s) {
    for (int d = 0; d < 8; d++) {
        static const int D[8][2] = { { -1, 0 }, { 1, 0 }, { 0, -1 }, { 0, 1 }, { -1, -1 }, { 1, 1 }, { -1, 1 }, { 1, -1 } };
        float o = fmaxf(1.0f, px / 14);
        journal_text(c, (int)lroundf(x + D[d][0] * o), (int)lroundf(y + D[d][1] * o), px, 0x101010, s);
    }
    journal_text(c, (int)lroundf(x), (int)lroundf(y), px, rgb, s);
}

static void draw_marks(JournalCanvas* c, float u) {
    int l = c->lang;
    float tx = g_mouse_live ? g_mx : g_pw / 2.0f, ty = g_mouse_live ? g_my : g_ph / 2.0f, best = 18 * u;
    memset(&g_hit, 0, sizeof g_hit);
#define TRY(W, I, X, Y) do { float d_ = hypotf((X) - tx, (Y) - ty); if (d_ < best) { best = d_; g_hit.what = (W); g_hit.i = (I); g_hit.x = (X); g_hit.y = (Y); } } while (0)
    /* the treasure maps' grottos (G / LB), close enough only */
    if (g_worldmap_grottos)
        for (int i = 0; i < g_ngrottos; i++) {
            Grotto* g = &g_grottos[i];
            if (!seen_at((float)g->x, (float)g->y)) continue;
            float x = sx_of((float)g->x), y = sy_of((float)g->y);
            if (x < -20 || y < -20 || x > g_pw + 20 || y > g_ph + 20) continue;
            float r = 5.5f * u, px[3] = { x - r, x + r, x }, py[3] = { y + r * 0.7f, y + r * 0.7f, y - r };
            float ox[3] = { px[0] - 1.6f * u, px[1] + 1.6f * u, px[2] }, oy[3] = { py[0] + 1.1f * u, py[1] + 1.1f * u, py[2] - 1.8f * u };
            poly(ox, oy, 3, 0x1A1208, 0.9f); poly(px, py, 3, 0xB0773A, 1);
            TRY(4, i, x, y);
        }
    /* the gathering spots: a star for each of its places that sparkles (or will on coming back);
     * none once gathered; their states unknown yet (a field never walked): all, without the glint */
    for (int i = 0; i < g_nspots; i++) {
        Spot* s = &g_spots[i]; int known, m = spot_mask(i, &known);
        for (int j = 0; j < s->n; j++) {
            if (!((m >> j) & 1) || !seen_at((float)s->x[j], (float)s->y[j])) continue;
            float x = sx_of((float)s->x[j]), y = sy_of((float)s->y[j]);
            if (x < -20 || y < -20 || x > g_pw + 20 || y > g_ph + 20) continue;
            float r = (j ? 5.0f : 6.5f) * u * (g_k < 0.8f ? 1.3f : 1);
            star(x, y + 0.8f * u, r + 1.8f * u, 0x2A1E00, 0.85f); star(x, y, r, 0xFFD54A, 1);
            if (known) {                                         /* (its glint: it is there for sure) */
                float a = r * 0.9f, t = fmaxf(1, 0.9f * u), gx = x + r * 0.75f, gy = y - r * 0.75f;
                float px[4] = { gx - a * 0.5f, gx, gx + a * 0.5f, gx }, py[4] = { gy, gy - t, gy, gy + t };
                float qx[4] = { gx - t, gx, gx + t, gx }, qy[4] = { gy, gy - a * 0.5f, gy, gy + a * 0.5f };
                poly(px, py, 4, 0xFFFFFF, 0.95f); poly(qx, qy, 4, 0xFFFFFF, 0.95f);
            }
            TRY(3, i * 8 + j, x, y);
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
            TRY(5, 0, x, y);
        } else {
            /* (a circle that holds it, not centred on it: a hint, not the answer) */
            uint32_t h = (uint32_t)(g_tm_x * 7) * 2654435761u ^ (uint32_t)(g_tm_y * 13) * 40503u;
            float R = 230 / g_k, ang = (h % 628) / 100.0f, off = R * 0.55f * ((h >> 10) % 100) / 100.0f;
            float cx = x + cosf(ang) * off, cy = y + sinf(ang) * off * 0.8f;
            for (int k = 0; k < 48; k += 2) {                      /* dashed */
                float a0 = k * 6.2831853f / 48, a1 = (k + 1) * 6.2831853f / 48;
                for (float a = a0; a < a1; a += 0.01f) { disc(cx + cosf(a) * R, cy + sinf(a) * R * 0.8f, 1.6f * u, 0xF4D26A, 0.9f); }
            }
            float d = hypotf(cx - (g_mouse_live ? g_mx : g_pw / 2.0f), (cy - (g_mouse_live ? g_my : g_ph / 2.0f)) / 0.8f);
            if (d < R && !g_hit.what) { g_hit.what = 6; g_hit.x = cx; g_hit.y = cy - R * 0.8f + 30 * u; }
        }
    }
    /* the places */
    for (int i = 0; i < g_nplaces; i++) {
        Place* p = &g_places[i];
        if (!strcmp(p->kind, "puits") || !seen_at((float)p->x, (float)p->y)) continue;   /* (the wells: the picture shows them) */
        float x = sx_of((float)p->x), y = sy_of((float)p->y);
        if (x < -40 || y < -40 || x > g_pw + 40 || y > g_ph + 40) continue;
        float r = (!strcmp(p->kind, "village") || !strcmp(p->kind, "chateau") ? 8.5f : 7.0f) * u;
        disc(x, y + 1.2f * u, r + 2.4f * u, 0x000000, 0.45f);
        disc(x, y, r + 1.8f * u, 0xF4F0E6, 1);
        disc(x, y, r, kind_rgb(p->kind), 1);
        TRY(2, i, x, y);
    }
    /* their names, close enough */
    if (g_k < 1.6f)
        for (int i = 0; i < g_nplaces; i++) {
            Place* p = &g_places[i];
            if ((strcmp(p->kind, "village") && strcmp(p->kind, "chateau") && (g_k > 0.9f || !strcmp(p->kind, "puits"))) || !seen_at((float)p->x, (float)p->y)) continue;
            const char* n = p->name[l][0] ? p->name[l] : p->name[0];
            float px = 15 * u, x = sx_of((float)p->x), y = sy_of((float)p->y);
            if (x < -200 || y < -40 || x > g_pw + 200 || y > g_ph + 40) continue;
            outlined(c, x - journal_text_width(px, n) / 2.0f, y + 11 * u, px, 0xF4F0E6, n);
        }
    /* the hero: a blue mark in a white ring, a gold edge */
    if (g_hero_ok) {
        float x = sx_of(g_hero_x), y = sy_of(g_hero_y), r = 7.5f * u;
        disc(x, y + 1.5f * u, r + 4.5f * u, 0x000000, 0.4f);
        disc(x, y, r + 4 * u, 0xE8B84A, 1); disc(x, y, r + 2.2f * u, 0xFFFFFF, 1); disc(x, y, r, 0x2D7FE0, 1);
        float px[3] = { x, x - r * 0.55f, x + r * 0.55f }, py[3] = { y - r * 0.6f, y + r * 0.45f, y + r * 0.45f };
        poly(px, py, 3, 0xFFFFFF, 0.95f);
        TRY(1, 0, x, y);
    }
#undef TRY
}

/* a window of our style: grey, see-through, a thin light frame */
static void panel(JournalCanvas* c, float x, float y, float w, float h, float u) {
    journal_box(c, (int)x, (int)y, (int)w, (int)h, 0x1C1E22, 0.82f);
    float t = fmaxf(1, 1.5f * u);
    journal_box(c, (int)x, (int)y, (int)w, (int)t, 0xB8B8B8, 0.9f); journal_box(c, (int)x, (int)(y + h - t), (int)w, (int)t, 0xB8B8B8, 0.9f);
    journal_box(c, (int)x, (int)y, (int)t, (int)h, 0xB8B8B8, 0.9f); journal_box(c, (int)(x + w - t), (int)y, (int)t, (int)h, 0xB8B8B8, 0.9f);
}

static const char* zone_name(int z, int l) {
    if (z < 1 || z > g_nzones) return "";
    return g_zones[z - 1].name[l][0] ? g_zones[z - 1].name[l] : g_zones[z - 1].name[0];
}

static void draw_info(JournalCanvas* c, float u) {
    int l = c->lang;
    static const char* const TITLE[NLANG] = { "World Map", "Carte du monde", "Weltkarte", "Mappa del mondo", "Mapa del mundo" };
    static const char* const HELP[NLANG] = {
        "Move: arrows, stick, drag    Zoom: wheel, PgUp/PgDn, triggers    Hero: Home / X    Fog: H / Y    Grottos: G / LB    Close: M, Esc / B",
        "D\xC3\xA9placer : fl\xC3\xA8""ches, stick, glisser    Zoom : molette, PgUp/PgDn, g\xC3\xA2""chettes    H\xC3\xA9ros : Origine / X    Brouillard : H / Y    Antres : G / LB    Fermer : M, \xC3\x89""chap / B",
        "Bewegen: Pfeile, Stick, Ziehen    Zoom: Mausrad, Bild\xE2\x86\x91/\xE2\x86\x93, Trigger    Held: Pos1 / X    Nebel: H / Y    Grotten: G / LB    Schlie\xC3\x9F""en: M, Esc / B",
        "Muovi: frecce, levetta, trascina    Zoom: rotella, PgSu/PgGi\xC3\xB9, grilletti    Eroe: Home / X    Nebbia: H / Y    Grotte: G / LB    Chiudi: M, Esc / B",
        "Mover: flechas, stick, arrastrar    Zoom: rueda, RePag/AvPag, gatillos    H\xC3\xA9roe: Inicio / X    Niebla: H / Y    Grutas: G / LB    Cerrar: M, Esc / B" };
    /* the title and the region under the cursor, top left */
    float tx = g_mouse_live ? g_mx : g_pw / 2.0f, ty = g_mouse_live ? g_my : g_ph / 2.0f;
    float mx = g_vx + (tx - g_pw / 2.0f) * g_k, my = g_vy + (ty - g_ph / 2.0f) * g_k;
    const char* region = seen_at(mx, my) ? zone_name(zone_at(mx, my), l) : "?";
    float tp = 26 * u, rp = 19 * u, w = fmaxf(journal_text_width(tp, TITLE[l]), journal_text_width(rp, region)) + 40 * u;
    panel(c, 20 * u, 20 * u, w, 84 * u, u);
    journal_text(c, (int)(40 * u), (int)(28 * u), tp, 0xF2C94C, TITLE[l]);
    journal_text(c, (int)(40 * u), (int)(66 * u), rp, 0xE8E8E8, region);
    /* the keys, bottom */
    float hp = 15 * u, hw = journal_text_width(hp, HELP[l]) + 40 * u;
    panel(c, (g_pw - hw) / 2, g_ph - 52 * u, hw, 36 * u, u);
    journal_text(c, (int)((g_pw - hw) / 2 + 20 * u), (int)(g_ph - 47 * u), hp, 0xD8D8D8, HELP[l]);
    /* the cursor's middle, when not the mouse (a stick, keys) */
    if (!g_mouse_live) {
        float cx = g_pw / 2.0f, cy = g_ph / 2.0f, a = 9 * u, t = fmaxf(1, 1.6f * u);
        journal_box(c, (int)(cx - a), (int)(cy - t / 2), (int)(a * 2), (int)t, 0xF4F0E6, 0.9f);
        journal_box(c, (int)(cx - t / 2), (int)(cy - a), (int)t, (int)(a * 2), 0xF4F0E6, 0.9f);
    }
    /* what is under it: a card beside it */
    if (!g_hit.what) return;
    static const char* const HERE[NLANG] = { "You are here", "Vous \xC3\xAAtes ici", "Ihr seid hier", "Sei qui", "Est\xC3\xA1s aqu\xC3\xAD" };
    static const char* const READY[NLANG] = { "Ready to gather", "Pr\xC3\xAAt \xC3\xA0 r\xC3\xA9""colter", "Bereit zum Sammeln", "Pronto da raccogliere", "Listo para recoger" };
    static const char* const TMF[NLANG] = { "Treasure map followed: its grotto", "Carte au tr\xC3\xA9sor suivie : son antre", "Verfolgte Schatzkarte: ihre Grotte", "Mappa seguita: la sua grotta", "Mapa seguido: su gruta" };
    static const char* const TMZ[NLANG] = { "Treasure map followed", "Carte au tr\xC3\xA9sor suivie", "Verfolgte Schatzkarte", "Mappa del tesoro seguita", "Mapa del tesoro seguido" };
    static const char* const TMZ2[NLANG] = { "Its grotto is somewhere in this circle", "Son antre est quelque part dans ce cercle", "Ihre Grotte liegt irgendwo in diesem Kreis", "La sua grotta \xC3\xA8 in questo cerchio", "Su gruta est\xC3\xA1 en este c\xC3\xADrculo" };
    static const char* const GATHER[NLANG] = { "Gathering spot", "Point de r\xC3\xA9""colte", "Sammelstelle", "Punto di raccolta", "Punto de recolecci\xC3\xB3n" };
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
        Spot* s = &g_spots[g_hit.i / 8];
        snprintf(t1, sizeof t1, "%s", s->name[l][0] ? s->name[l] : s->name[0]);
        { int known; spot_mask(g_hit.i / 8, &known); snprintf(t2, sizeof t2, "%s", known ? READY[l] : GATHER[l]); }
        pic = icon(s->item); pics = 48 * u;
    } else if (g_hit.what == 5) {
        snprintf(t1, sizeof t1, "%s", TMF[l]); snprintf(t2, sizeof t2, "%s", zone_name(zone_at(g_tm_x, g_tm_y), l));
    } else if (g_hit.what == 6) {
        snprintf(t1, sizeof t1, "%s", TMZ[l]); snprintf(t2, sizeof t2, "%s", TMZ2[l]);
    } else {
        Grotto* g = &g_grottos[g_hit.i];
        snprintf(t1, sizeof t1, GROT[l], g->id);
        snprintf(t2, sizeof t2, "%s", zone_name(zone_at((float)g->x, (float)g->y), l));
    }
    float p1 = 20 * u, p2 = 16 * u, pad = 14 * u;
    float tw = fmaxf(journal_text_width(p1, t1), journal_text_width(p2, t2));
    float bw = tw + pad * 2 + (pic ? pics + pad : 0), bh = fmaxf(64 * u, pic ? pics + pad * 2 : 0);
    float bx = g_hit.x + 22 * u, by = g_hit.y - bh / 2;
    if (bx + bw > g_pw - 10 * u) bx = g_hit.x - 22 * u - bw;
    if (by < 10 * u) by = 10 * u; if (by + bh > g_ph - 70 * u) by = g_ph - 70 * u - bh;
    panel(c, bx, by, bw, bh, u);
    float x = bx + pad;
    if (pic) { blit(pic, x, by + (bh - pics) / 2, pics, pics, 1); x += pics + pad; }
    journal_text(c, (int)x, (int)(by + bh / 2 - 26 * u), p1, 0xF2C94C, t1);
    journal_text(c, (int)x, (int)(by + bh / 2 + 4 * u), p2, 0xD8D8D8, t2);
}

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
    if (!g_dirty) return g_out;
    g_dirty = 0; *changed = 1;
    draw_world();
    g_t = g_out; g_tw = w; g_th = h;
    JournalCanvas c = { g_out, w, h, 1, 0, 0, 0, 0, w, h, lang() };
    float u = h / 1080.0f; if (u < 0.6f) u = 0.6f;
    draw_marks(&c, u);
    g_t = g_out; g_tw = w; g_th = h;
    draw_info(&c, u);
    return g_out;
}
