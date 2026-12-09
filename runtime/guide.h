/* Copyright (C) 2026 recompsmith, TitanFr199. SPDX-License-Identifier: GPL-3.0-or-later */
/* The guide (guide.c): to the destination chosen on the world map, an arrow
 * at the top of the screen; on a field, the hero walking there by himself
 * (T, or the world map's Guide: the way from the field's own collision). */
#pragma once
#include <stdint.h>

void guide_toggle_walk(void);                 /* walking there, or not any more */
int guide_walking(void);
/* every frame: the d-pad's buttons for the hero (up, down, left, right: their
 * bits); player: the player's own buttons (any: the walk stops) */
uint16_t guide_keys(uint16_t player, uint16_t up, uint16_t down, uint16_t left, uint16_t right);
/* the arrow's picture (premultiplied RGBA) at s pixels per unit; NULL: none */
const uint8_t* guide_picture(float s, int* pw, int* ph, int* changed);
const char* guide_message(void);             /* something to say (once), or NULL */
