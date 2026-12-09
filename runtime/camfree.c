/* Copyright (C) 2026 recompsmith. SPDX-License-Identifier: GPL-3.0-or-later */
/* Modern > Turn the camera all the way round (camfree.h).
 *
 * How the game turns the camera (func_020a212c, USA; once a frame on the
 * field, the camera's object in r0): while L or R is held (and the place lets
 * the camera turn at all), the camera's angle (+0x70, 0..2 pi = 0..0x6488) goes
 * up or down a little, is brought back into 0..2 pi (func_02030f30), then kept
 * within 45 degrees of where the place's camera starts (0xC91 .. 0x57F7), and
 * set (func_0202e6a8, which rebuilds the camera from it) and kept at +0x220.
 *
 * With the option on, the angle the game set is the one before the 45-degree
 * limit: the camera goes all the way round, as far as L and R are held. Where
 * the game doesn't let the camera turn at all, nothing changes; cut scenes
 * move the camera as they always did. Off: the game exactly as it is. */
#include "nds.h"
#include "camfree.h"

int g_camfree = 0;

static int32_t s_free = -1;             /* this frame's angle before the limit, or -1 */
static uint32_t s_cam, s_val;           /* the camera whose +0x220 is to hold s_val */

static uint32_t eur(uint32_t usa) { return usa + (rom_is_eur() ? 0x10u : 0u); }

/* func_02030f30: an angle brought back into 0..2 pi */
void hook_AngleWrap(Cpu* c, void (*orig)(Cpu*)) {
    uint32_t lr = c->r[14];
    orig(c);
    if (g_camfree && (lr == eur(0x020A234Cu) || lr == eur(0x020A23B0u))) s_free = (int32_t)c->r[0];   /* L, R */
}

/* func_0202e6a8: the camera's angle set */
void hook_CameraSetAngle(Cpu* c, void (*orig)(Cpu*)) {
    if (s_free >= 0 && (c->r[14] == eur(0x020A2374u) || c->r[14] == eur(0x020A23D8u))) {
        c->r[1] = (uint32_t)s_free;
        s_cam = c->r[0]; s_val = (uint32_t)s_free;
    }
    s_free = -1;
    orig(c);
}

/* func_020a212c: the field's camera, once a frame */
void hook_CameraTurn(Cpu* c, void (*orig)(Cpu*)) {
    s_free = -1; s_cam = 0;
    orig(c);
    if (s_cam) mem_write32(s_cam + 0x220, s_val);   /* (it kept the angle within the limit) */
    s_cam = 0;
}
