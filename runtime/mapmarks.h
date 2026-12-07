/* Copyright (C) 2026 recompsmith, TitanFr199. SPDX-License-Identifier: GPL-3.0-or-later */
/* Modern: markers on the map (the top screen) for the chests, pots,
 * barrels, bookshelves and quest givers of the place the party is in
 * (mapmarks.c). */
#pragma once
#include <stdint.h>

extern int g_mapmarks;             /* show them */
extern int g_mapmarks_opened;      /* ...also the ones already emptied or done (greyed) */
extern int g_mapmarks_monsters;    /* the monsters walking nearby, as red dots */
extern int g_mapmarks_gather;      /* the fields' gathering spots (alchemy ingredients), as stars */
extern int g_map_legend;           /* a legend of the marks shown, under the place's name */
extern int g_mapmarks_round;       /* the map shown round around the hero (no legend then: out of its view) */
extern int g_interior_maps;        /* inside a house (the game shows the town): the room's plan instead, from its walls */

#define MAPMARKS_R 3               /* overlay pixels per DS pixel */
#define MAPMARKS_W (256 * MAPMARKS_R)
#define MAPMARKS_H (192 * MAPMARKS_R)

/* Once a frame: what the map shows now. 1 if the overlay picture changed
 * (*rgba: premultiplied RGBA, MAPMARKS_W x MAPMARKS_H, rows top-down, or
 * NULL when there is nothing to draw). */
int mapmarks_update(const uint8_t** rgba);
/* 1 while the top screen shows a page (an item's card) instead of the map. */
int mapmarks_top_page(void);
/* The mouse over the map, in top-screen pixels (x < 0: not over it). */
void mapmarks_hover(float x, float y);
/* Once a frame, with the field's screen (its 2D picture and how it is
 * composed with the 3D, gpu2d.c): 1 while a shop's buy list is on it. Its
 * lines' kind signs are rubbed out of px/info; *rgba: the items' icons over
 * that screen (premultiplied RGBA, MAPMARKS_W x MAPMARKS_H), *changed 1 when
 * that picture changed. desc_y >= 0: the chosen item's icon too, big
 * (SHOP_DESC_ICON square) at (SHOP_DESC_X, desc_y), where the layout puts
 * its description. */
#define SHOP_DESC_X    18
#define SHOP_DESC_ICON 32
uint16_t mapmarks_shop_key(void);                                /* the shop's chosen line: its item (0 none) */
int mapmarks_shop(uint32_t* px, uint8_t* info, int desc_y, const uint8_t** rgba, int* changed);
/* The bag's list's lines on show (hero: the leader's things instead): their
 * items' keys; *sel the chosen line (-1: unknown). 0: not found. */
int mapmarks_bag_list(int hero, uint16_t keys[8], int* sel);
/* The bag's list (bag_pieces()): the n lines' items' icons (keys; 0xFFFF
 * none) at x, from y0, dy apart, size s; the chosen one's big at (bx, by),
 * size bs (0: none); its path (as mapmarks_menu()); in the overlay's 256 x
 * 192 units (as mapmarks_shop()). 1: drawn again (gl_set_icons()). */
int mapmarks_bag(const uint16_t* keys, int n, float x, float y0, float dy, float s, int sel, float bx, float by, float bs,
                 const char* first, float fx, float fy, float fh, const float* chev, int nchev, float ch, const uint8_t** rgba);
/* The menus' path: its first word (left at fx, middle at fy, fh high) and
 * the marks "›" between its words (chev: x, y each, ch high). 1: drawn again. */
int mapmarks_menu(const char* first, float fx, float fy, float fh, const float* chev, int nchev, float ch, const uint8_t** rgba);
int mapmarks_menu_off(void);                                      /* (1: there was something) */
float mapmarks_text_w(const char* s, float h);                    /* a text's width, h high (the overlay's units) */

/* Where the hero is on the top screen's map (DS pixels), for the round
 * minimap to centre on him; g_map_hero_ok 0: not known now. */
extern float g_map_hero[2];
extern int g_map_hero_ok;

/* The round minimap (frontend_sdl.c round_source()), after mapmarks_update():
 * mapmarks_round_src(): the map's background this frame (*eng 0 engine A, 1
 * engine B; *bg 0 or 1): 1 when the top screen shows the map now, 0 when
 * not (then *why: 1 a page, the treasure map or a fade to black: the round
 * map fades out; 0 anything else (a menu, a message, loading): it stays as
 * it was). *plan 1: a house's plan instead (the overlay draws it; no
 * background then). */
int mapmarks_round_src(int* eng, int* bg, int* plan, int* why);
/* Where the party is in that background's tile map (its pixels, 0..256 or
 * 512, unscrolled: the DS screen's (x, y) + BGnHOFS/VOFS), and where it
 * faces (*dir in radians, 0 up the map, clockwise; < -9 not known: drawn
 * from its moves). 0 when not sure now (then nothing is drawn from it: the
 * last sure place stays). On foot: the hero (g_map_hero). In a vehicle (the
 * Starflight Express, the ship) this is where its place belongs: mapmarks.c
 * vehicle_pos(). */
int mapmarks_round_pos(float* x, float* y, float* dir);
int mapmarks_round_world(void);                                 /* the world's map (train, ship): it wraps round */
int mapmarks_map_sprite(uint16_t a0, uint16_t a1, uint16_t a2); /* a sprite of the map's screen that is one of the map's marks */
/* The round minimap's list of the kinds of monsters near (their colours on
 * the map, names, how many): premultiplied RGBA, rows top-down, at the
 * overlay's scale (MAPMARKS_R pixels per DS pixel); *rgba NULL: none. 1 if
 * it changed. */
int mapmarks_species(const uint8_t** rgba, int* w, int* h);
