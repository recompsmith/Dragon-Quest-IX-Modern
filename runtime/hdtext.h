/* Copyright (C) 2026 recompsmith. SPDX-License-Identifier: GPL-3.0-or-later */
/* HD text: the game's text drawn again on the graphics card at full
 * resolution, from a TrueType font or the game's own letters smoothed.
 *
 * The game draws each letter (1 bit per pixel, 12 rows) into a 4-bit tile
 * buffer in main RAM (func_0205b36c, hooked: hooks.txt), which is later
 * copied into VRAM and shown on a background. Every pixel of a letter's box
 * gets a tag (which letter, where in it); the tags follow the copies (DMA,
 * the BIOS's CpuSet, memcpy) and are forgotten when anything else writes
 * there. The 2D engines then know, per screen pixel, which letter is shown
 * there: they leave the letters out of the picture and list them, and the
 * GL renderer draws them on top at full resolution (gl_render.c). */
#pragma once
#include <stdint.h>

extern int g_hdtext_on;                       /* set by the frontend (Enhanced only) */
extern int g_hdtext_obs;   /* the letters read without the HD text drawn (pages that need the game's words: Attributes) */
extern int g_hdtext_any;                      /* some memory carries tags */

/* memory */
void hdtext_write(const uint8_t* p, const uint8_t* v, int size);   /* ...before it: a text window's letter written again unchanged stays (HDT_WIN) */
void hdtext_copy(uint32_t dst, uint32_t src, uint32_t bytes);       /* a copy (after the bytes moved) */
uint32_t hdtext_tag(uint32_t src2);           /* the tag of a VRAM pixel: src2 = byte address * 2 + high nibble */

/* tags: bit 31 set, then the letter (18 bits), x in it (5), y (4), ink (1) */
#define HDT_INST(t)  (((t) >> 13) & 0x3FFFF)
#define HDT_LX(t)    (((t) >> 8) & 31)
#define HDT_LY(t)    (((t) >> 4) & 15)
#define HDT_INK(t)   ((t) & 1)
#define HDT_TAG(inst, x, y, ink) (0x80000000u | (uint32_t)(inst) << 13 | (uint32_t)(x) << 8 | (uint32_t)(y) << 4 | (uint32_t)(ink))
#define HDT_WIN      2u                       /* (bit 1) a text window's letter (GlyphBlit): written again unchanged, it keeps its tags */

/* per frame, from the 2D engines */
typedef struct { int x, y, w; int font, glyph; uint32_t color; int has_color; uint32_t inst; int whole_box; int vy0, vy1, vx0, vx1; } HdGlyph;   /* glyph: for hdtext_render; whole_box: shown in all its box (hdtext_seen_ink); vy0..vy1, vx0..vx1: the rows, the columns of its box seen (a window over the rest) */
void hdtext_frame_start(void);
void hdtext_seen(int eng, uint32_t tag, int x, int y, int ink_shown, uint32_t rgb);   /* a letter's pixel shows at (x, y) (its ink in this colour) */
/* a letter's ink shows at (x, y), where only its ink carries tags (letters drawn into sprites): it shows in all its box */
void hdtext_seen_ink(int eng, uint32_t tag, int x, int y, uint32_t rgb);
extern uint8_t g_hdtext_mask[2][256 * 192];   /* 255 where a letter's box shows */
extern uint32_t g_hdtext_ink[2][256 * 192];   /* where a letter's ink shows: 0xFF000000 | its colour (the game's own letter, as without the HD text) */
int hdtext_glyphs(int eng, const HdGlyph** out);
extern int hdtext_lines[16][2], hdtext_nlines, hdtext_gap[16][2];   /* hdtext_text's lines: top row, right end */
int hdtext_text(int eng, int x0, int y0, int x1, int y1, char* out, int max, uint32_t* rgb, int (*icons)[4], int* nicons, int max_icons);   /* the letters in a box as UTF-8 ("\x01": an icon, its box in icons) */                    /* this frame's letters, in drawing order */

/* letters drawn into a texture (GlyphCell): a 4-bit texture, w x h, at p
 * (rows of w / 2 bytes); rgba: it decoded. out (w * HDT_R x h * HDT_R RGBA)
 * gets its letters at full resolution, in the colours they show; 0: no letters */
int hdtext_texture(const uint8_t* p, int w, int h, const uint8_t* rgba, uint8_t* out);
uint32_t hdtext_texture_key(const uint8_t* p, int w, int h);       /* which letters it holds (0: none) */
int hdtext_texture_letter(const uint8_t* p, int w, int h, int* glyph, int* ox, int* copies);   /* the one letter it holds (1), where its box starts, its shadow's offset */

/* the letters at high resolution: R pixels per DS pixel, 12 rows */
#define HDT_R 8
void hdtext_set_font(const char* name);       /* "original", or a .ttf file (fonts/, the system's fonts) */
int hdtext_font_ok(void);                     /* the TrueType font was found */
/* coverage (0-255) of one letter, (w * HDT_R) x (12 * HDT_R); 0 if unknown */
int hdtext_render(int glyph, uint8_t* out, int stride, int* w);
/* Letters at the PC font's own spacing: a at xa (its box, DS pixels; moved
 * by shift), b next at xb on the same line: how far b moves across. A space
 * between them is the PC font's; figures side by side and the game's own
 * letters keep the game's spacing; a gap wider than a space (another column)
 * starts again from 0. k: DS pixels per pixel of the letters (1: the usual);
 * extra: DS pixels a takes beyond its letter (its shadow). */
float hdtext_follow(int ga, float xa, int gb, float xb, float shift, float k, float extra);
uint32_t hdtext_font_gen(void);               /* changes when the font does (the GPU's copies are stale) */

/* The game's own letters (its windows' font, as in main RAM), for text the
 * PC version draws itself: a character's picture (12 rows, w pixels; the
 * game puts 1 pixel between letters, a space is 4 more); 0 if the game has no
 * such letter (or its font isn't loaded yet). kern: pixels added between two
 * letters. */
int hdtext_game_letter(int cp, uint16_t rows[12], int* w);
int hdtext_game_kern(int cpa, int cpb);
