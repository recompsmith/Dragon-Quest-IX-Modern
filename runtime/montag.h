/* Battles, Modern option: each monster's name, weaknesses, HP and MP over it (montag.c). */
#pragma once
#include <stdint.h>

#define MONTAG_MAX 8
typedef struct {
    int slot;                    /* the monster's record (0..7): its layer */
    const uint8_t* pic;          /* premultiplied RGBA, pw x ph pixels */
    int pw, ph, wu, hu;          /* ...its size in its own units (4 to a DS pixel) */
    float x, y;                  /* where its head is on the 3D screen (DS pixels: 0..256, 0..192) */
    int changed;                 /* the picture is new */
} MontagTag;

/* this frame's tags at s pixels per DS pixel (0: not in a battle) */
int montag_frame(float s, MontagTag* out);
