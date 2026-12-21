/* Copyright (C) 2026 recompsmith, TitanFr199. SPDX-License-Identifier: GPL-3.0-or-later */
/* The guide (guide.h): to the destination chosen on the world map (worldmap.c).
 *
 * The arrow: at the top of the screen, which way and how far, from where the
 * hero is on the world map (the fields' camera looks north, as the map: its
 * up is the screen's).
 *
 * The walk: on a field, the hero walks there by himself (the d-pad's buttons
 * pressed for him). The way: the field's own collision (its .col2: the
 * floors, the walls, mapmarks_field_tris) laid on a grid of GRID field units,
 * the cells a step apart joined when their floors are close enough in
 * height, A* from the hero. The destination on another field: the cell of
 * this one nearest to it on the world map, then on (the next field's edge);
 * there, again. Any button of the player's, a fight, a town: it stops. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "nds.h"
#include "journal.h"
#include "mapmarks.h"
#include "worldmap.h"
#include "guide.h"

#define GRID 0.5f                    /* field units a cell */
#define STEP_UP 1.2f                 /* the most a floor may rise or fall from a cell to the next (the cliffs are walls: steps between floors are walked) */
#define WALL_R 0.45f                 /* field units: a wall's half thickness (a cell's half diagonal and more: no gap between two) */
#define NB 8

static char g_field[8];               /* the field the grid is of */
static int g_gw, g_gh; static float g_gx0, g_gz0;
static float* g_floor;               /* a cell's floor height (NAN: none) */
static uint8_t* g_block;             /* a wall across it */

static int g_walk;                   /* walking there */
static int* g_path; static int g_npath, g_pathi;
static float g_tx, g_tz; static int g_tcross;   /* where on this field; 1: then on, over its edge */
static int g_stuck_n; static float g_last_x, g_last_z; static int g_last_t, g_t;
static char g_msg[128];

const char* guide_message(void) { if (!g_msg[0]) return NULL; static char m[128]; memcpy(m, g_msg, sizeof m); g_msg[0] = 0; return m; }
int guide_walking(void) { return g_walk; }

static int lang(void) { return g_fw_language >= 1 && g_fw_language <= 5 ? g_fw_language - 1 : 0; }
static void say(const char* const t[5]) { snprintf(g_msg, sizeof g_msg, "%s", t[lang()]); }

/* ---------------------------------------------------------------- the field's grid */
static void grid_free(void) { free(g_floor); free(g_block); g_floor = NULL; g_block = NULL; g_gw = g_gh = 0; g_field[0] = 0; }

static int grid_build(const char* code) {
    if (!strncmp(g_field, code, 3) && g_floor) return 1;
    grid_free();
    float* t; int n = mapmarks_field_tris(code, &t);
    if (n <= 0) { free(t); return 0; }
    float x0 = 1e9f, x1 = -1e9f, z0 = 1e9f, z1 = -1e9f;
    for (int i = 0; i < n; i++) for (int k = 0; k < 3; k++) {
        float x = t[10 * i + 3 * k], z = t[10 * i + 3 * k + 2];
        if (x < x0) x0 = x; if (x > x1) x1 = x; if (z < z0) z0 = z; if (z > z1) z1 = z;
    }
    g_gx0 = x0 - 1; g_gz0 = z0 - 1; g_gw = (int)((x1 - x0 + 2) / GRID) + 1; g_gh = (int)((z1 - z0 + 2) / GRID) + 1;
    if (g_gw <= 0 || g_gh <= 0 || (long)g_gw * g_gh > 4000000) { free(t); g_gw = g_gh = 0; return 0; }
    size_t N = (size_t)g_gw * g_gh;
    g_floor = malloc(N * sizeof(float)); g_block = calloc(N, 1);
    if (!g_floor || !g_block) { free(t); grid_free(); return 0; }
    for (size_t i = 0; i < N; i++) g_floor[i] = NAN;
    /* the floors: each cell's middle under a floor, its height there (the highest: a bridge over the river) */
    for (int i = 0; i < n; i++) {
        const float* v = &t[10 * i];
        if (fabsf(v[9]) < 0.45f) continue;
        float ax = v[0], az = v[2], bx = v[3], bz = v[5], cx = v[6], cz = v[8];
        float den = (bz - cz) * (ax - cx) + (cx - bx) * (az - cz);
        if (fabsf(den) < 1e-6f) continue;
        int i0 = (int)floorf((fminf(ax, fminf(bx, cx)) - g_gx0) / GRID), i1 = (int)ceilf((fmaxf(ax, fmaxf(bx, cx)) - g_gx0) / GRID);
        int j0 = (int)floorf((fminf(az, fminf(bz, cz)) - g_gz0) / GRID), j1 = (int)ceilf((fmaxf(az, fmaxf(bz, cz)) - g_gz0) / GRID);
        for (int j = j0 < 0 ? 0 : j0; j <= j1 && j < g_gh; j++)
            for (int k = i0 < 0 ? 0 : i0; k <= i1 && k < g_gw; k++) {
                float px = g_gx0 + (k + 0.5f) * GRID, pz = g_gz0 + (j + 0.5f) * GRID;
                float l1 = ((bz - cz) * (px - cx) + (cx - bx) * (pz - cz)) / den, l2 = ((cz - az) * (px - cx) + (ax - cx) * (pz - cz)) / den, l3 = 1 - l1 - l2;
                if (l1 < -0.02f || l2 < -0.02f || l3 < -0.02f) continue;
                float h = l1 * v[1] + l2 * v[4] + l3 * v[7]; float* f = &g_floor[(size_t)j * g_gw + k];
                if (isnan(*f) || h > *f) *f = h;
            }
    }
    /* the walls: across the cells whose floor they rise from or above */
    for (int i = 0; i < n; i++) {
        const float* v = &t[10 * i];
        if (fabsf(v[9]) >= 0.45f) continue;
        int a = 0, b = 1; float best = -1;
        for (int p = 0; p < 3; p++) for (int q = p + 1; q < 3; q++) {
            float dx = v[3 * p] - v[3 * q], dz = v[3 * p + 2] - v[3 * q + 2];
            if (dx * dx + dz * dz > best) { best = dx * dx + dz * dz; a = p; b = q; }
        }
        float lo = fminf(v[1], fminf(v[4], v[7])), hi = fmaxf(v[1], fmaxf(v[4], v[7]));
        float ax = v[3 * a], az = v[3 * a + 2], bx = v[3 * b], bz = v[3 * b + 2], dx = bx - ax, dz = bz - az, l2 = dx * dx + dz * dz;
        int i0 = (int)floorf((fminf(ax, bx) - WALL_R - g_gx0) / GRID), i1 = (int)ceilf((fmaxf(ax, bx) + WALL_R - g_gx0) / GRID);
        int j0 = (int)floorf((fminf(az, bz) - WALL_R - g_gz0) / GRID), j1 = (int)ceilf((fmaxf(az, bz) + WALL_R - g_gz0) / GRID);
        for (int j = j0 < 0 ? 0 : j0; j <= j1 && j < g_gh; j++)
            for (int k = i0 < 0 ? 0 : i0; k <= i1 && k < g_gw; k++) {
                float px = g_gx0 + (k + 0.5f) * GRID - ax, pz = g_gz0 + (j + 0.5f) * GRID - az;
                float u = l2 > 0 ? (px * dx + pz * dz) / l2 : 0; u = u < 0 ? 0 : u > 1 ? 1 : u;
                float ex = px - u * dx, ez = pz - u * dz;
                if (ex * ex + ez * ez > WALL_R * WALL_R) continue;
                float f = g_floor[(size_t)j * g_gw + k];
                if (isnan(f) || (hi > f + 0.3f && lo < f + 1.5f)) g_block[(size_t)j * g_gw + k] = 1;
            }
    }
    free(t);
    snprintf(g_field, sizeof g_field, "%.3s", code);
    return 1;
}

static int walkable(int c) { return !isnan(g_floor[c]) && !g_block[c]; }
static int cell_of(float x, float z) {
    int k = (int)floorf((x - g_gx0) / GRID), j = (int)floorf((z - g_gz0) / GRID);
    return k < 0 || j < 0 || k >= g_gw || j >= g_gh ? -1 : j * g_gw + k;
}
static int nearest_walkable(int c, int R) {                        /* the nearest walkable cell within R cells */
    if (c < 0) return -1;
    if (walkable(c)) return c;
    int cx = c % g_gw, cy = c / g_gw, best = -1; float bd = 1e9f;
    for (int y = cy - R; y <= cy + R; y++) for (int x = cx - R; x <= cx + R; x++) {
        if (x < 0 || y < 0 || x >= g_gw || y >= g_gh) continue;
        int i = y * g_gw + x; float d = (float)((x - cx) * (x - cx) + (y - cy) * (y - cy));
        if (d < bd && walkable(i)) { bd = d; best = i; }
    }
    return best;
}

/* ---------------------------------------------------------------- the way (A*) */
static const int DX[NB] = { 1, -1, 0, 0, 1, 1, -1, -1 }, DY[NB] = { 0, 0, 1, -1, 1, -1, 1, -1 };
static int step_ok(int a, int b) { return walkable(b) && fabsf(g_floor[a] - g_floor[b]) <= STEP_UP; }

typedef struct { float f; int c; } Node;
static void heap_push(Node* h, int* n, Node x) { int i = (*n)++; while (i && h[(i - 1) / 2].f > x.f) { h[i] = h[(i - 1) / 2]; i = (i - 1) / 2; } h[i] = x; }
static Node heap_pop(Node* h, int* n) {
    Node top = h[0], x = h[--*n]; int i = 0;
    for (;;) { int l = 2 * i + 1, r = l + 1, m = i; if (l < *n && h[l].f < x.f) m = l; if (r < *n && h[r].f < (m == i ? x.f : h[l].f)) m = r; if (m == i) break; h[i] = h[m]; i = m; }
    if (*n) h[i] = x;
    return top;
}

/* from s: the way to t, or (t < 0) to the reachable cell nearest to (mx, my) on the world map; the path in g_path */
static int plan(int s, int t, float mx, float my) {
    size_t N = (size_t)g_gw * g_gh;
    float* g = malloc(N * sizeof(float)); int* from = malloc(N * sizeof(int)); Node* h = malloc(N * NB * sizeof(Node) / 2 + 64 * sizeof(Node));
    if (!g || !from || !h) { free(g); free(from); free(h); return 0; }
    for (size_t i = 0; i < N; i++) { g[i] = 1e30f; from[i] = -1; }
    int nh = 0, cap = (int)(N * NB / 2 + 64), best = s; float bestd = 1e30f;
    int tx = t >= 0 ? t % g_gw : 0, ty = t >= 0 ? t / g_gw : 0;
    g[s] = 0; heap_push(h, &nh, (Node){ 0, s });
    while (nh) {
        Node n = heap_pop(h, &nh); int c = n.c;
        if (c == t) { best = t; break; }
        if (t < 0) {                                              /* (the cell nearest the destination: checked as it is reached) */
            float x = g_gx0 + (c % g_gw + 0.5f) * GRID, z = g_gz0 + (c / g_gw + 0.5f) * GRID, px, py;
            if (worldmap_field_to_map(g_field, x, z, &px, &py)) { float d = hypotf(px - mx, py - my) + g[c] * 0.02f; if (d < bestd) { bestd = d; best = c; } }
        }
        int cx = c % g_gw, cy = c / g_gw;
        for (int k = 0; k < NB; k++) {
            int x = cx + DX[k], y = cy + DY[k];
            if (x < 0 || y < 0 || x >= g_gw || y >= g_gh) continue;
            int d = y * g_gw + x;
            if (!step_ok(c, d)) continue;
            if (k >= 4 && (!step_ok(c, cy * g_gw + x) || !step_ok(c, y * g_gw + cx))) continue;   /* (no corner cut through a wall) */
            float ng = g[c] + (k < 4 ? 1.0f : 1.41421f);
            if (ng >= g[d]) continue;
            g[d] = ng; from[d] = c;
            float hh = t >= 0 ? hypotf((float)(x - tx), (float)(y - ty)) : 0;
            if (nh < cap) heap_push(h, &nh, (Node){ ng + hh, d });
        }
    }
    int ok = best >= 0 && (best == s || from[best] >= 0);
    if (ok) {
        int L = 0; for (int c = best; c >= 0; c = from[c]) L++;
        free(g_path); g_path = malloc(sizeof(int) * (size_t)L); g_npath = L; g_pathi = 0;
        if (g_path) for (int c = best, i = L - 1; c >= 0; c = from[c], i--) g_path[i] = c; else ok = 0;
    }
    free(g); free(from); free(h);
    return ok;
}

/* ---------------------------------------------------------------- walking */
static void stop(const char* const why[5]) { g_walk = 0; free(g_path); g_path = NULL; g_npath = 0; if (why) say(why); }

static const char* const NO_DEST[5] = { "Choose a destination on the world map first (M, then A on a mark)", "Choisis d'abord une destination sur la carte du monde (M, puis A sur un rep\xC3\xA8re)",
    "W\xC3\xA4hle zuerst ein Ziel auf der Weltkarte (M, dann A auf einer Markierung)", "Scegli prima una destinazione sulla mappa del mondo (M, poi A su un segno)", "Elige primero un destino en el mapa del mundo (M, luego A sobre una marca)" };
static const char* const NOT_FIELD[5] = { "The guide walks on the fields only", "Le guide ne marche que sur les terrains", "Der F\xC3\xBC""hrer l\xC3\xA4uft nur im Freien", "La guida cammina solo sui terreni", "El gu\xC3\xAD""a solo camina por los campos" };
static const char* const ARRIVED[5] = { "Arrived", "Arriv\xC3\xA9 \xC3\xA0 destination", "Angekommen", "Arrivato", "Has llegado" };
static const char* const STUCK[5] = { "The guide can't find the way from here", "Le guide ne trouve pas de chemin d'ici", "Der F\xC3\xBC""hrer findet von hier keinen Weg", "La guida non trova la strada da qui", "El gu\xC3\xAD""a no encuentra el camino desde aqu\xC3\xAD" };
static const char* const STOPPED[5] = { "Guide: stopped", "Guide : arr\xC3\xAAt\xC3\xA9", "F\xC3\xBC""hrer: angehalten", "Guida: fermata", "Gu\xC3\xAD""a: detenido" };
static const char* const WALKING[5] = { "Guide: on the way (any button stops it)", "Guide : en route (n'importe quel bouton l'arr\xC3\xAAte)", "F\xC3\xBC""hrer: unterwegs (jede Taste h\xC3\xA4lt an)", "Guida: in cammino (qualsiasi tasto la ferma)", "Gu\xC3\xAD""a: en camino (cualquier bot\xC3\xB3n lo detiene)" };

static int replan(const char* code, float hx, float hz) {
    char df[16]; float fx, fz, mx, my;
    if (!worldmap_destination(df, sizeof df, &fx, &fz, &mx, &my, NULL)) return 0;
    if (!grid_build(code)) return 0;
    int s = nearest_walkable(cell_of(hx, hz), 6);
    if (s < 0) return 0;
    if (!strncmp(df, code, 3)) {
        int t = nearest_walkable(cell_of(fx, fz), 8);
        if (t < 0) return 0;
        g_tx = fx; g_tz = fz; g_tcross = 0;
        return plan(s, t, 0, 0);
    }
    g_tcross = 1;                                                 /* (another field: this one's nearest cell to it, then on) */
    if (!plan(s, -1, mx, my)) return 0;
    int last = g_path[g_npath - 1];
    g_tx = g_gx0 + (last % g_gw + 0.5f) * GRID; g_tz = g_gz0 + (last / g_gw + 0.5f) * GRID;
    return 1;
}

void guide_toggle_walk(void) {
    if (g_walk) { stop(STOPPED); return; }
    char df[16]; float fx, fz, mx, my;
    if (!worldmap_destination(df, sizeof df, &fx, &fz, &mx, &my, NULL)) { say(NO_DEST); return; }
    char code[16]; float x, z;
    if (mapmarks_whereabouts(code, sizeof code, &x, &z) != 2) { say(NOT_FIELD); return; }
    if (!replan(code, x, z)) { say(STUCK); return; }
    g_walk = 1; g_stuck_n = 0; g_last_x = x; g_last_z = z; g_last_t = g_t;
    say(WALKING);
}

/* the d-pad's buttons for the hero this frame (the player's own: player) */
uint16_t guide_keys(uint16_t player, uint16_t up, uint16_t down, uint16_t left, uint16_t right) {
    g_t++;
    if (!g_walk) return player;
    if (player) { stop(STOPPED); return player; }                 /* (the player's hands back on the controls) */
    char code[16]; float x, z;
    int w = mapmarks_whereabouts(code, sizeof code, &x, &z);
    if (w != 2) { stop(NULL); return player; }                    /* (a town, a fight: over; the destination stays) */
    if (strncmp(code, g_field, 3)) { if (!replan(code, x, z)) { stop(STUCK); return player; } }   /* (another field: on) */
    /* there? */
    if (!g_tcross && hypotf(x - g_tx, z - g_tz) < 1.0f) { stop(ARRIVED); worldmap_clear_destination(); return player; }
    /* stuck? (no headway in a second and a half): the way again, twice, then given up */
    if (g_t - g_last_t > 90) {
        if (hypotf(x - g_last_x, z - g_last_z) < 0.4f) {
            if (++g_stuck_n > 2 || !replan(code, x, z)) { stop(STUCK); return player; }
        } else g_stuck_n = 0;
        g_last_x = x; g_last_z = z; g_last_t = g_t;
    }
    /* toward the path's cell a little ahead (the nearest on it, then 4 cells on) */
    float dx, dz;
    if (g_npath > 0) {
        int bi = g_pathi; float bd = 1e9f;
        for (int i = g_pathi; i < g_npath && i < g_pathi + 40; i++) {
            float px = g_gx0 + (g_path[i] % g_gw + 0.5f) * GRID, pz = g_gz0 + (g_path[i] / g_gw + 0.5f) * GRID, d = hypotf(px - x, pz - z);
            if (d < bd) { bd = d; bi = i; }
        }
        if (bd > 3.0f) { if (!replan(code, x, z)) { stop(STUCK); return player; } bi = 0; }   /* (off the way: again) */
        g_pathi = bi;
        int ai = bi + 4 < g_npath ? bi + 4 : g_npath - 1, c = g_path[ai];
        dx = g_gx0 + (c % g_gw + 0.5f) * GRID - x; dz = g_gz0 + (c / g_gw + 0.5f) * GRID - z;
        if (ai == g_npath - 1 && g_tcross) {                      /* (at this field's end: on, toward the destination on the map) */
            float hx, hy, mx, my, fx, fz; char df[16];
            if (worldmap_hero(&hx, &hy) && worldmap_destination(df, sizeof df, &fx, &fz, &mx, &my, NULL) && hypotf(dx, dz) < 1.5f) { dx = mx - hx; dz = my - hy; }
        }
    } else { dx = g_tx - x; dz = g_tz - z; }
    if (hypotf(dx, dz) < 0.05f) return player;
    /* eight ways (the d-pad), the nearest to it */
    float a = atan2f(dz, dx); int o = (int)lroundf(a / 0.7853982f) & 7;   /* 0 right, 1 down-right, 2 down... */
    static const int R[8] = { 1, 1, 0, 0, 0, 0, 0, 1 }, D[8] = { 0, 1, 1, 1, 0, 0, 0, 0 }, Lf[8] = { 0, 0, 0, 1, 1, 1, 0, 0 }, U[8] = { 0, 0, 0, 0, 0, 1, 1, 1 };
    return (uint16_t)((R[o] ? right : 0) | (D[o] ? down : 0) | (Lf[o] ? left : 0) | (U[o] ? up : 0));
}

/* ---------------------------------------------------------------- the arrow */
static uint8_t* g_pic; static int g_pw, g_ph; static float g_last_ang = 1e9f; static int g_last_dist = -1; static char g_last_name[96];

const uint8_t* guide_picture(float s, int* pw, int* ph, int* changed) {
    *changed = 0;
    char df[16]; float fx, fz, mx, my, hx, hy; const char* name = NULL;
    if (!worldmap_destination(df, sizeof df, &fx, &fz, &mx, &my, &name) || !worldmap_hero(&hx, &hy)) return NULL;
    char code[16]; float x, z;
    if (mapmarks_whereabouts(code, sizeof code, &x, &z) != 2) return NULL;   /* (the fields only) */
    float ang = atan2f(my - hy, mx - hx);
    int dist = (int)lroundf(hypotf(mx - hx, my - hy) * 0.27f);      /* (the map's pixels to the fields' steps, about) */
    if (!strncmp(df, code, 3)) dist = (int)lroundf(hypotf(fx - x, fz - z));
    int W = (int)(300 * s), H = (int)(58 * s);
    if (W != g_pw || H != g_ph) { free(g_pic); g_pic = malloc((size_t)W * H * 4); g_pw = W; g_ph = H; g_last_ang = 1e9f; if (!g_pic) return NULL; }
    if (fabsf(ang - g_last_ang) < 0.03f && dist == g_last_dist && !strcmp(name ? name : "", g_last_name)) { *pw = W; *ph = H; return g_pic; }
    g_last_ang = ang; g_last_dist = dist; snprintf(g_last_name, sizeof g_last_name, "%s", name ? name : "");
    memset(g_pic, 0, (size_t)W * H * 4);
    JournalCanvas c = { g_pic, W, H, 1, 0, 0, 0, 0, W, H, lang() };
    journal_box(&c, 0, 0, W, H, 0x1C1E22, 0.82f);
    journal_box(&c, 0, 0, W, (int)fmaxf(1, s * 1.2f), 0xB8B8B8, 0.9f); journal_box(&c, 0, H - (int)fmaxf(1, s * 1.2f), W, (int)fmaxf(1, s * 1.2f), 0xB8B8B8, 0.9f);
    journal_box(&c, 0, 0, (int)fmaxf(1, s * 1.2f), H, 0xB8B8B8, 0.9f); journal_box(&c, W - (int)fmaxf(1, s * 1.2f), 0, (int)fmaxf(1, s * 1.2f), H, 0xB8B8B8, 0.9f);
    /* the arrow: gold, in a round */
    float cx = H / 2.0f + 4 * s, cy = H / 2.0f, r = H * 0.36f, ca = cosf(ang), sa = sinf(ang);
    for (int yy = 0; yy < H; yy++) for (int xx = 0; xx < (int)(H + 8 * s) && xx < W; xx++) {
        float px = xx + 0.5f - cx, py = yy + 0.5f - cy, d = hypotf(px, py);
        uint8_t* o = &g_pic[((size_t)yy * W + xx) * 4];
        float ring = fminf(fmaxf(r + 1.5f * s - d, 0), 1) - fminf(fmaxf(r - 0.2f * s - d, 0), 1);
        /* (the arrow's shape, turned: tip ahead, two barbs back) */
        float u = px * ca + py * sa, v = -px * sa + py * ca, in = 0;
        if (u > -r * 0.55f && u < r * 0.8f) {
            float half = u > r * 0.1f ? (r * 0.8f - u) * 0.75f : r * 0.22f;
            if (u > r * 0.1f || fabsf(v) < half) in = fminf(fmaxf(half - fabsf(v) + 0.5f, 0), 1);
        }
        float a = fmaxf(ring * 0.9f, in);
        if (a <= 0) continue;
        uint32_t rgb = in > 0 ? 0xF2C94C : 0xF4F0E6;
        float k = 1 - a;
        o[0] = (uint8_t)(((rgb >> 16) & 255) * a + o[0] * k); o[1] = (uint8_t)(((rgb >> 8) & 255) * a + o[1] * k); o[2] = (uint8_t)((rgb & 255) * a + o[2] * k); o[3] = (uint8_t)(255 * a + o[3] * k);
    }
    char b[64]; static const char* const STEPS[5] = { "%d steps", "%d pas", "%d Schritte", "%d passi", "%d pasos" };
    snprintf(b, sizeof b, STEPS[lang()], dist);
    float tx = H + 12 * s;
    journal_text(&c, (int)tx, (int)(6 * s), 18 * s, 0xF2C94C, name ? name : "");
    journal_text(&c, (int)tx, (int)(30 * s), 15 * s, 0xD8D8D8, b);
    if (g_walk) { static const char* const W2[5] = { "walking", "en route", "unterwegs", "in cammino", "en camino" }; journal_text(&c, (int)(W - 10 * s - journal_text_width(14 * s, W2[lang()])), (int)(31 * s), 14 * s, 0x9FD39F, W2[lang()]); }
    *pw = W; *ph = H; *changed = 1;
    return g_pic;
}
