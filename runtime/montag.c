/* Battles, Modern option: over each monster, small and without a box, its
 * name, the signs of the elements it is weak to, and two thin bars for its HP
 * and MP (its mockup: "Infos monstres au combat – C : discret").
 *
 * From main RAM, the battle's data (European and American alike):
 * - the monsters' records, 8 of them 0xA4 apart from 0x022A4638 (the cheats'
 *   "oneshot"): +0 HP, +2 MP, +4 max HP, +6 max MP (u16); +0x3E.. 7 bytes, how
 *   much of an element's damage it takes, in %: fire, ice, wind, blast,
 *   earth, dark, light (100 normal; above: weak to it);
 * - each one's battle actor, found once by the word pointing at its record:
 *   +4 its body (+4, +8, +12 where it stands, fx32), +0x14 its name with its
 *   letter ("babourin A"), in the game's letters.
 * Where that is on the screen: the battle's camera (gpu3d_battle_project);
 * how high it stands there: the highest vertex drawn near it at its depth
 * (gpu3d_track): its head, its arms raised.
 * The game runs the same: nothing it reads changes. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "nds.h"
#include "gpu3d.h"
#include "journal.h"
#include "text.h"
#include "romdata.h"
#include "montag.h"

int party_in_battle(void);

#define RECS     0x022A4638u
#define REC_GAP  0xA4u
#define N        MONTAG_MAX

static uint8_t* ram(uint32_t a) { return &g_main_ram[a & (MAIN_RAM_SIZE - 1)]; }
static uint16_t rd16(uint32_t a) { uint16_t v; memcpy(&v, ram(a), 2); return v; }
static uint32_t rd32(uint32_t a) { uint32_t v; memcpy(&v, ram(a), 4); return v; }
static int is_ram(uint32_t a) { return a >= 0x02000000u && a < 0x02400000u; }

static uint32_t g_actor[N];                    /* where each record's pointer was found (0: not yet) */
static uint64_t g_looked;                      /* the last frame the RAM was searched */

static int actor_ok(uint32_t at, uint32_t rec) {
    if (!at || rd32(at) != rec) return 0;
    uint32_t body = rd32(at + 4);
    if (!is_ram(body)) return 0;
    const uint8_t* n = ram(at + 0x14);
    return n[0] >= 0x20 && n[0] < 0x80;
}
static void find_actors(void) {
    uint32_t want[N]; int miss = 0;
    for (int i = 0; i < N; i++) {
        uint32_t rec = RECS + REC_GAP * (uint32_t)i;
        want[i] = rd16(rec + 4) ? rec : 0;
        if (want[i] && !actor_ok(g_actor[i], rec)) { g_actor[i] = 0; miss++; }
    }
    if (!miss || g_frame - g_looked < 30) return;           /* (a monster without its actor yet: looked for twice a second) */
    g_looked = g_frame;
    for (uint32_t a = 0; a + 4 <= MAIN_RAM_SIZE; a += 4) {
        uint32_t w; memcpy(&w, &g_main_ram[a], 4);
        if (w < RECS || w >= RECS + REC_GAP * N || (w - RECS) % REC_GAP) continue;
        int i = (int)((w - RECS) / REC_GAP);
        if (want[i] && !g_actor[i] && actor_ok(0x02000000u + a, w)) g_actor[i] = 0x02000000u + a;
    }
}

/* ---------------------------------------------------------------- the pictures */

typedef struct { char name[32]; uint8_t weak; uint8_t hp, mp; float s; unsigned font; } Look;   /* (bars in 64ths) */
static struct { Look look; uint8_t* pic; int pw, ph, wu, hu; } g_pic[N];

/* a sign as a picture (montag_icons.h, TitanFr199's set of 08/12): the stone ring as wide as the old dot,
 * its glow around; scaled with 2x2 samples a pixel from the premultiplied 64x64 picture */
#include "montag_icons.h"
static void sign(const JournalCanvas* c, float cx, float cy, float r, int k) {
    float u = c->u, X = cx * u, Y = cy * u, H = r * u / MONTAG_ICON_RING;      /* (half the picture's side, in pixels) */
    const unsigned char* s = MONTAG_ICONS[k];
    for (int y = (int)(Y - H); y <= (int)(Y + H); y++)
        for (int x = (int)(X - H); x <= (int)(X + H); x++) {
            if (x < 0 || y < 0 || x >= c->pw || y >= c->ph) continue;
            float acc[4] = { 0, 0, 0, 0 };
            for (int sy = 0; sy < 2; sy++) for (int sx = 0; sx < 2; sx++) {
                float fx = ((x + (sx + 0.5f) / 2 - X) / (2 * H) + 0.5f) * MONTAG_ICON - 0.5f;
                float fy = ((y + (sy + 0.5f) / 2 - Y) / (2 * H) + 0.5f) * MONTAG_ICON - 0.5f;
                int ix = (int)floorf(fx), iy = (int)floorf(fy); float tx = fx - ix, ty = fy - iy;
                for (int j = 0; j < 4; j++) {
                    int qx = ix + (j & 1), qy = iy + (j >> 1);
                    if (qx < 0 || qy < 0 || qx >= MONTAG_ICON || qy >= MONTAG_ICON) continue;
                    float w = ((j & 1) ? tx : 1 - tx) * ((j >> 1) ? ty : 1 - ty) / 4;
                    const unsigned char* q = &s[(qy * MONTAG_ICON + qx) * 4];
                    for (int ch = 0; ch < 4; ch++) acc[ch] += q[ch] * w;
                }
            }
            if (acc[3] <= 0.5f) continue;
            float a = acc[3] / 255;
            uint8_t* p = &c->rgba[((size_t)y * c->pw + x) * 4];
            for (int ch = 0; ch < 3; ch++) p[ch] = (uint8_t)(acc[ch] + p[ch] * (1 - a) + 0.5f);
            p[3] = (uint8_t)(acc[3] + p[3] * (1 - a) + 0.5f);
        }
}
static void bar(const JournalCanvas* c, int x, int y, int w, int h, int fill64, uint32_t rgb) {
    journal_box(c, x - 1, y - 1, w + 2, h + 2, 0x000000, 0.55f);                  /* (its shadow, so it reads on grass and on sky) */
    journal_box(c, x, y, w, h, 0x101216, 0.80f);
    int f = (w * fill64 + 63) / 64;
    if (fill64 > 0 && f < 1) f = 1;
    if (f > 0) journal_box(c, x, y, f, h, rgb, 1.0f);
}
/* its picture, made again only when what it shows changes (units: 4 to a DS pixel):
 * as the mockup C, no box, its name with its weaknesses' signs beside it, the two
 * thin bars under it from where the name starts */
static void draw(int i, const Look* l) {
    const float NAME = 30, R = 9, STEP = 20;
    const int BW = 74, BH = 4;
    int nw = journal_text_width(NAME, l->name), nweak = 0;
    for (int k = 0; k < 7; k++) nweak += (l->weak >> k) & 1;
    int line = nw + 1 + (nweak ? 6 + (int)(nweak * STEP) : 0);
    int W = (line > BW ? line : BW) + 8, H = 54;
    float u = l->s / 4;
    int pw = (int)(W * u + 0.5f), ph = (int)(H * u + 0.5f);
    uint8_t* p = (uint8_t*)realloc(g_pic[i].pic, (size_t)pw * ph * 4);
    if (!p) return;
    memset(p, 0, (size_t)pw * ph * 4);
    g_pic[i].pic = p; g_pic[i].pw = pw; g_pic[i].ph = ph; g_pic[i].wu = W; g_pic[i].hu = H;
    JournalCanvas c = { p, pw, ph, u, 0, 0, 0, 0, W, H, 0 };
    const int x0 = 4;
    {   /* the name: drawn alone, its letters' edges then made solid (small, the HD font's soft edges read grey
         * beside the game's own pixel letters), a dark shadow under, white over */
        uint8_t* t = (uint8_t*)calloc((size_t)pw * ph, 4);
        if (t) {
            JournalCanvas tc = { t, pw, ph, u, 0, 0, 0, 0, W, H, 0 };
            journal_text(&tc, x0, 2, NAME, 0xFFFFFF, l->name);
            int d = (int)(u * 1.5f + 0.5f); if (d < 1) d = 1;
            for (int pass = 0; pass < 2; pass++)
                for (int y = 0; y < ph; y++) for (int x = 0; x < pw; x++) {
                    int sx = pass ? x : x - d, sy = pass ? y : y - d;
                    if (sx < 0 || sy < 0) continue;
                    float a = t[((size_t)sy * pw + sx) * 4 + 3] / 255.0f;
                    if (sx > 0) { float a1 = t[((size_t)sy * pw + sx - 1) * 4 + 3] / 255.0f; if (a1 > a) a = a1; }   /* (a pixel bolder: as thick as the game's letters) */
                    if (a <= 0) continue;
                    a = a * 2.2f; if (a > 1) a = 1;
                    if (!pass) a *= 0.85f;
                    float c = pass ? 255.0f : 16.0f;
                    uint8_t* o = &p[((size_t)y * pw + x) * 4];
                    for (int k = 0; k < 3; k++) o[k] = (uint8_t)(c * a + o[k] * (1 - a) + 0.5f);
                    o[3] = (uint8_t)(255 * a + o[3] * (1 - a) + 0.5f);
                }
            free(t);
        }
    }
    float cx = (float)(x0 + nw + 7) + R;
    for (int k = 0; k < 7; k++) if ((l->weak >> k) & 1) { sign(&c, cx, 19, R, k); cx += STEP; }
    bar(&c, x0, 40, BW, BH, l->hp, 0x6CCF5A);
    bar(&c, x0, 47, BW, BH, l->mp, 0x4D8EE8);
}

/* ---------------------------------------------------------------- each frame */
int montag_frame(float s, MontagTag* out) {
    static int tracking;
    if (!party_in_battle()) { if (tracking) { gpu3d_track(0, NULL, NULL); tracking = 0; } memset(g_actor, 0, sizeof g_actor); return 0; }
    find_actors();
    float tx[N], tw[N]; int slot[N], nt = 0, n = 0;
    float sx[N], sy[N];
    for (int i = 0; i < N; i++) {
        uint32_t rec = RECS + REC_GAP * (uint32_t)i;
        int hp = rd16(rec), mp = rd16(rec + 2), mhp = rd16(rec + 4), mmp = rd16(rec + 6);
        if (!mhp || !hp || hp > mhp || !g_actor[i]) continue;
        uint32_t body = rd32(g_actor[i] + 4);
        int32_t at[3] = { (int32_t)rd32(body + 4), (int32_t)rd32(body + 8), (int32_t)rd32(body + 12) };
        float x, y, w;
        if (!gpu3d_battle_project(at, &x, &y, &w) || x < -1.6f || x > 1.6f) continue;
        tx[nt] = x; tw[nt] = w; slot[nt] = i; sx[nt] = x; sy[nt] = y; nt++;
        (void)mp; (void)mmp;
    }
    gpu3d_track(nt, tx, tw); tracking = 1;
    for (int t = 0; t < nt; t++) {
        int i = slot[t];
        uint32_t rec = RECS + REC_GAP * (uint32_t)i;
        int hp = rd16(rec), mp = rd16(rec + 2), mhp = rd16(rec + 4), mmp = rd16(rec + 6);
        Look l; memset(&l, 0, sizeof l);
        char raw[24]; memcpy(raw, ram(g_actor[i] + 0x14), 20); raw[20] = 0;
        romdata_clean_name(raw, l.name, sizeof l.name);
        if (l.name[0] >= 'a' && l.name[0] <= 'z') l.name[0] = (char)(l.name[0] - 32);
        for (int k = 0; k < 7; k++) if (*ram(rec + 0x3E + (uint32_t)k) > 100) l.weak |= (uint8_t)(1 << k);
        l.hp = (uint8_t)(hp * 64 / mhp); l.mp = (uint8_t)(mmp ? (mp > mmp ? 64 : mp * 64 / mmp) : 0);
        l.s = s; l.font = text_font_gen();
        int changed = 0;
        if (!g_pic[i].pic || memcmp(&l, &g_pic[i].look, sizeof l)) { g_pic[i].look = l; draw(i, &l); changed = 1; }
        if (!g_pic[i].pic) continue;
        float top = gpu3d_track_top(t);
        float head = top > -1.5f ? top : sy[t] + 0.45f;                               /* (its head not seen yet: a little above where it stands) */
        {   float ct, cb; if (gpu3d_track_cursor(t, &ct, &cb) && ct > head) head = ct + 0.02f; }   /* (the target arrow over it: the tag over the arrow, not under it) */
        static float hs[N]; static uint64_t hs_at[N];                                  /* (smoothed: arms waving, a breath, the tag stays put) */
        if (g_frame - hs_at[i] > 10) hs[i] = head; else hs[i] += (head - hs[i]) * 0.12f;
        hs_at[i] = g_frame; head = hs[i];
        MontagTag* o = &out[n++];
        o->slot = i; o->pic = g_pic[i].pic; o->pw = g_pic[i].pw; o->ph = g_pic[i].ph; o->wu = g_pic[i].wu; o->hu = g_pic[i].hu;
        o->x = (sx[t] + 1) * 128; o->y = (1 - head) * 96; o->changed = changed;
    }
    return n;
}
