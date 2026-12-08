/* Copyright (C) 2026 recompsmith. SPDX-License-Identifier: GPL-3.0-or-later */
/* Modern > Text speed (frontend_sdl.c paces the game): is a message being
 * typed out letter by letter right now?
 *
 * The messages' windows' steps (MsgStep, MsgStep2: once a frame each) read their next letter
 * (MsgChar) as their delay runs out: a letter read inside a step is a letter
 * typed. The front end runs the game faster (fast) or as fast as it can
 * (instant, or B held) while that goes on, and at its own pace again as soon
 * as the page is whole: the game waits for A as ever, nothing is skipped. */
#include "cpu.h"
#include "nds.h"
#include <stdint.h>

static int g_in_step;
static uint64_t g_typed_at = (uint64_t)-1000;

void hook_MsgStep(Cpu* c, void (*orig)(Cpu*)) {
    g_in_step++;
    orig(c);
    g_in_step--;
}

void hook_MsgStep2(Cpu* c, void (*orig)(Cpu*)) {
    g_in_step++;
    orig(c);
    g_in_step--;
}

void hook_MsgChar(Cpu* c, void (*orig)(Cpu*)) {
    if (g_in_step) g_typed_at = g_frame;
    orig(c);
}

/* 1: a message's letters were typed in the last 3 frames (the game types one
 * every frame or two) */
int textspeed_typing(void) { return g_frame - g_typed_at <= 3; }
