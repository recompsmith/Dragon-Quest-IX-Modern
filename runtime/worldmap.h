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
extern int g_worldmap_fog, g_worldmap_grottos; /* settings.ini worldmap_fog, worldmap_grottos (off by default) */

/* Once a frame while playing (closed too): where the hero is, the fog lifted
 * around him. Cheap. */
void worldmap_tick(void);

/* While open, from the frontend: */
enum { WM_CLOSE, WM_OK, WM_FOG, WM_GROTTOS, WM_HERO, WM_ZOOM_IN, WM_ZOOM_OUT };
int worldmap_input(int k);                     /* a WM_ key; 1 if it changed the picture */
/* the view moved (dx, dy: -1..1 each, a stick or held keys; zoom: < 0 in,
 * > 0 out), dt seconds since the last call */
void worldmap_move(float dx, float dy, float zoom, float dt);
void worldmap_mouse(float x, float y, int left_down);   /* the mouse over the window (its pixels); dragging pans */
void worldmap_wheel(float x, float y, float steps);     /* > 0 in, at the mouse */
/* the window's picture (premultiplied RGBA, rows top-down, w x h); *changed 1
 * when redrawn */
const uint8_t* worldmap_picture(int w, int h, int* changed);
