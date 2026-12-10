/* Copyright (C) 2026 recompsmith. SPDX-License-Identifier: GPL-3.0-or-later */
/* Reading the game's own files from the ROM (implemented in mapmarks.c,
 * shared with the journal): NitroFS paths, Level-5's GPC2 packs, their
 * script records and their texts' letter codes. Read only. */
#pragma once
#include <stdint.h>

/* A file of the ROM by its path ("data/prm/itemname.gp2"), or NULL. Points into the ROM. */
const uint8_t* romdata_file(const char* path, uint32_t* size);
/* A file in a GPC2 pack, by name, unpacked (caller frees), or NULL. */
uint8_t* romdata_gpc_file(const uint8_t* d, uint32_t n, const char* name, uint32_t* size);

/* The game's script records: u16 tag, u8 count, 2-bit types (0 a string,
 * 1 a number, 2 a float), then the words. */
#define REC_MAX 64
typedef struct { int tag, n; uint8_t type[REC_MAX]; uint32_t v[REC_MAX]; } Rec;   /* n: the words kept (at most REC_MAX) */
/* The next record from *p (stops at `end` or the 0xFFFF end mark); 0 at the end. */
int romdata_rec_next(const uint8_t* b, uint32_t end, uint32_t* p, Rec* r);

/* A text's letter codes (<'e>...) as UTF-8, grammar notes ([...]) and other codes left out. */
void romdata_clean_name(const char* s, char* out, size_t cap);

/* An item's name (data/prm/itemname.gp2) in the game's language, as UTF-8, or NULL. */
const char* romdata_item_name(uint16_t key);
/* An item by its name, as the game shows it (case and spaces aside), in the game's language: 0 none. */
uint16_t romdata_item_key(const char* name);
/* an equipment's stats (attack, defence, deftness, agility, magical might, magical mending,
 * max HP, max MP, block in tenths of a %), its slot (0 weapon, 1 body, 2 shield, 3 head,
 * 4 arms, 5 legs, 6 feet, 7 accessory) and who can wear it (bit vocation - 1): 0 not one */
enum { EQ_ATK, EQ_DEF, EQ_DEX, EQ_AGI, EQ_MIGHT, EQ_MEND, EQ_HP, EQ_MP, EQ_BLOCK, EQ_N };
int romdata_equip(uint16_t key, int* slot, int16_t st[EQ_N], uint16_t* jobs);
/* The Wardrobe (Records): a kind's equipment (0 weapons, 1 shields, 2 head, 3 torso,
 * 4 arms, 5 legs, 6 feet, 7 accessories) in the game's order, at most max: how many */
int romdata_wardrobe(int kind, uint16_t* keys, int max);
/* ...an equipment's bit in the Wardrobe's flags (-1: none) */
int romdata_wardrobe_bit(uint16_t key);
/* An item's description in the game's language (UTF-8): 0 none */
int romdata_item_desc(uint16_t key, char* out, size_t cap);
/* An item's icon, size x size, straight RGBA (0 see-through): 0 none */
int romdata_item_icon(uint16_t key, uint8_t* rgba, int size);
/* The Item list (Records): a kind's items (0 heals, 1 others used, 2 alchemy's,
 * 3 seeds, 4 others, 5 important) in the game's order: how many */
int romdata_items(int kind, uint16_t* keys, int max);
/* ...an item's bit in the list's flags (-1: none), its price (0 none) */
int romdata_item_bit(uint16_t key, int* price);
/* The monster list (Records): a family's entries (0..13), an entry's number shown, data
 * number (its defeats', description's, drops' key) and name; a monster's description */
int romdata_monsters(int fam, int* idx, int max);
int romdata_monster(int i, int* num, int* data, char* name, size_t cap);
int romdata_monster_desc(int data, char* out, size_t cap);
/* Who drops an item (their data numbers), what a monster drops (keys) */
int romdata_item_droppers(uint16_t key, int* data, int max);
int romdata_monster_drops(int data, uint16_t* keys, int max);
/* The Alchimanach's recipes: how many; the i-th's number, result, ingredients (0 none), how many each */
int romdata_recipe_count(void);
int romdata_recipe(int i, int* num, uint16_t* result, uint16_t ing[3], int qty[3]);
/* A monster's experience, gold, common and rare drops (by its entry in the list) */
int romdata_monster_stats(int entry, int* exp, int* gold, uint16_t* common, uint16_t* rare);

/* how romdata_item_icon makes an icon bigger (gl_xbr with OpenGL); NULL: its pixels as they are */
extern void (*g_romdata_upscale)(const uint8_t* src, int w, int h, int f, uint8_t* dst);

/* The accolades (Records): their numbers in the game's order; one's name (a woman's if
 * female), kind (0 deeds, 1 the story's end, 2 grottoes and jobs, 6 a job renewed, 7 a
 * skill) and rank; its text, `who` given it */
int romdata_titles(int* ids, int max);
int romdata_title(int id, int female, char* name, size_t cap, int* cat, int* rank);
int romdata_title_desc(int id, const char* who, int female, char* out, size_t cap);
/* The quests: the one numbered num's place in the game's own lists (-1 none); its texts
 * (1 its name, 2 short, 3 long, 4..10 as it goes on, 11 once done, 12 where to find it) */
int romdata_quest_idx(int num);
int romdata_quest_text(int num, int field, int female, char* out, size_t cap);
