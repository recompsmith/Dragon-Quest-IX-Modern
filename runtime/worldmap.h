/* Copyright (C) 2026 recompsmith, TitanFr199. SPDX-License-Identifier: GPL-3.0-or-later */
/* The world map (M, or Share / Capture on a controller): the whole of the
 * world over the game, which waits meanwhile. The picture is the game's own
 * model of the world drawn from above, made from the player's ROM at build
 * time (tools/worldmap -> game/worldmap/); on it the places, the regions,
 * the gathering spots, the treasure maps' grottos, and the hero where he is.
 * The parts of the world not seen yet can stay under a fog (Y / H: on, off),
 * kept per save slot in saves/worldmap-seen-<slot>.bin (worldmap.c). */
#pragma once
#include <stdint.h>

int worldmap_available(void);                  /* game/worldmap/ is there (the build made it) */
int worldmap_open(void);                       /* 1 while shown */
void worldmap_toggle(void);
void worldmap_show_tmap(void);                  /* while open: the view on the treasure map followed (its grotto, or its circle) */
void worldmap_set_slot(int slot);              /* the save slot played: its fog */
extern int g_worldmap_fog, g_worldmap_grottos; /* settings.ini worldmap_fog_on (on by default), worldmap_grottos (off) */
extern int g_worldmap_noui;                     /* settings.ini worldmap_hide_ui: only the map */
extern int g_worldmap_show;                     /* settings.ini worldmap_show: the places' kinds and the gathering spots shown (bits) */

/* Once a frame while playing (closed too): where the hero is, the fog lifted
 * around him. Cheap. */
void worldmap_tick(void);

/* While open, from the frontend: */
enum { WM_CLOSE, WM_OK, WM_FOG, WM_GROTTOS, WM_HERO, WM_ZOOM_IN, WM_ZOOM_OUT,
       WM_FILTERS,                              /* the panel (what is shown): its rows by keys, or back to the map */
       WM_UP, WM_DOWN,                          /* the panel's rows (0: the panel isn't chosen: the map moves instead) */
       WM_BACK };                               /* back: out of the panel, out to the whole world, then closed */
int worldmap_input(int k);                     /* a WM_ key; 1 if it changed the picture */
/* the view moved (dx, dy: -1..1 each, a stick or held keys; zoom: < 0 in,
 * > 0 out), dt seconds since the last call */
void worldmap_move(float dx, float dy, float zoom, float dt);
void worldmap_mouse(float x, float y, int left_down);   /* the mouse over the window (its pixels); dragging pans */
void worldmap_click(float x, float y, int button);       /* a click (not a drag): 1 left (a region, a panel's row), 3 right (back) */
int worldmap_panel_focused(void);                        /* the panel has the keys (up, down: its rows) */
/* the keys' bar (the frontend's keybar.c picture, premultiplied RGBA), pad: the controller's shown */
void worldmap_set_keybar(const uint8_t* rgba, int w, int h, int pad, int changed);
void worldmap_wheel(float x, float y, float steps);     /* > 0 in, at the mouse */
/* the window's picture (premultiplied RGBA, rows top-down, w x h); *changed 1
 * when redrawn */
const uint8_t* worldmap_picture(int w, int h, int* changed);

/* The guide (guide.c): the destination chosen on the map (A / a click on a
 * mark; again: none), on its own field (field, x, z) and on the map; the
 * hero on the map; a field's point on the map. */
int worldmap_destination(char* field, int n, float* fx, float* fz, float* mx, float* my, const char** name);
void worldmap_clear_destination(void);
int worldmap_hero(float* mx, float* my);
int worldmap_field_to_map(const char* field, float x, float z, float* mx, float* my);
