/* Mods > Seeds: a small panel in the top right corner (outside battles) with what decides the contents of
 * pots, barrels and chests (dq9_rom_modding: docs/code/loot.md):
 *
 * - Pots, barrels, cupboards and blue chests are filled when an area loads (LootableContainerManager::
 *   LoadZoneContainers, main 0207bd34): LootDistribution::Sample (0207c18c) takes a roll of 0-99 from the
 *   C library's rand() (02003d14: state = state * 0x41C64E6D + 0x3039, (state >> 16) & 0x7FFF; the
 *   state at 020eef30) as rand() * 100 / 32767.0 (02032370), and walks the rank's list with it. The
 *   panel shows the state and the roll the next pot would get.
 * - Treasure map (grotto) chests: srand(seconds + map seed + floor) before the roll (func_0201afd0,
 *   0201b03c): the map's seed (GameState + 0x63e4: the grotto struct, its active map at +0x6c, the
 *   seed at +0x1a of it), and the chest timer: whole seconds of the OS tick since the moment kept at
 *   GameState + 0x3e8 (func_020105a8: ticks * 64 / 33513982). The tick is GetCurrentTimestamp's
 *   (020c8d5c): Timer 0's count under the overflows the OS counted (02111638 + 8).
 * - The battle generator ("seed B", the heal or "Hoimi" table's): GetBTRandom (main 020741d0) at
 *   02108ddc, 64 bits (state, multiplier 0x5D588B656C078965, increment 0x269EC3); a number is the top 32
 *   bits of the next state. Battles, rare drops and alchemy move it on (each heal, each hit: one or more
 *   steps). Alchemy (ov006 0215cef0) takes NextRandomMax(10000) / 100 and is a great success when that is
 *   below the recipe's chance. The panel shows the state, how many steps it moved since the panel
 *   started counting, and the roll the next alchemy would get.
 *
 * The data addresses are the same in the USA and the European ROM. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nds.h"
#include "text.h"
#include "seed_info.h"

#define GAMESTATE   0x020f33d8u
#define RAND_STATE  0x020eef30u
#define GROTTO      (GAMESTATE + 0x63e4u)
#define MAP         (GROTTO + 0x6cu)           /* the active treasure map (TreasureMapMetadata, 0x1c bytes) */
#define BT_RANDOM   0x02108ddcu                 /* struct Random: state, multiplier, increment (64 bits each) */

static int g_on;
static uint64_t g_bt_last; static long long g_bt_steps = -1;   /* seed B: its last state, steps counted */
static uint32_t* g_rgb; static uint8_t* g_out; static int g_cap, LW, LH;
static char g_last[600]; static int g_rect[4], g_ww, g_wh;

void seed_info_set(int on) { g_on = on; g_last[0] = 0; g_bt_steps = -1; }
int seed_info_on(void) { return g_on; }

static uint32_t rd32(uint32_t a) { const uint8_t* p = g_main_ram + (a & (MAIN_RAM_SIZE - 1)); return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint32_t rd16(uint32_t a) { const uint8_t* p = g_main_ram + (a & (MAIN_RAM_SIZE - 1)); return p[0] | p[1] << 8; }
static uint64_t rd64(uint32_t a) { return rd32(a) | (uint64_t)rd32(a + 4) << 32; }

/* The OS tick as GetCurrentTimestamp counts it: Timer 0 (prescaler 64, from 0) running since the OS
 * started it, read here without touching the timer (no IRQ raised early, the game's timing unchanged).
 * 0 when Timer 0 isn't set up that way. */
static uint64_t os_ticks(void) {
    static const uint32_t PRE[4] = { 1, 64, 256, 1024 };
    const Timer* t = &g_c9.timer[0];
    if (!(t->ctl & 0x80) || t->reload != 0 || (t->ctl & 4)) return 0;
    return (time_cycles() - t->start) / PRE[t->ctl & 3];
}

/* Seed B's steps since counting began: followed a frame at a time (up to 20000 steps a frame; more, or a
 * new seed: counting starts again). */
static void bt_follow(uint64_t now, uint64_t mul, uint64_t inc) {
    if (g_bt_steps < 0 || !mul) { g_bt_last = now; g_bt_steps = 0; return; }
    uint64_t x = g_bt_last;
    for (int i = 0; i <= 20000; i++) {
        if (x == now) { g_bt_steps += i; g_bt_last = now; return; }
        x = x * mul + inc;
    }
    g_bt_last = now; g_bt_steps = 0;                              /* (seeded again) */
}
void seed_info_redraw(void) {                                    /* (also follows seed B while the panel isn't shown) */
    g_last[0] = 0;
    if (g_on) bt_follow(rd64(BT_RANDOM), rd64(BT_RANDOM + 8), rd64(BT_RANDOM + 16));
}
/* NextRandomMax(max) as the game computes it: the top 32 bits / 4294967295.0 as a float, times max as a
 * float, cut to an int (at most max - 1). */
static int bt_max(uint64_t state, uint64_t mul, uint64_t inc, int max) {
    uint64_t nx = state * mul + inc;
    float f = (float)((double)(uint32_t)(nx >> 32) / 4294967295.0);
    int r = (int)((float)max * f);
    return r >= max ? max - 1 : r;
}

/* The lines of the panel (and 0 when there is nothing to show yet). */
static int lines(char out[6][80]) {
    if (!rd32(RAND_STATE) && !rd32(GAMESTATE)) return 0;
    uint32_t st = rd32(RAND_STATE), nx = st * 0x41C64E6Du + 0x3039u;
    int roll = (int)(100.0 * ((nx >> 16) & 0x7FFF) / 32767.0); if (roll > 99) roll = 99;
    int n = 0;
    snprintf(out[n++], 80, "Pots & barrels: %08X  next roll %d", st, roll);
    uint8_t type = g_main_ram[MAP & (MAIN_RAM_SIZE - 1)];
    if (type & 0x08) snprintf(out[n++], 80, "Treasure map seed: %04X", rd16(MAP + 0x1a));
    else if (type & 0x10) snprintf(out[n++], 80, "Treasure map: a legacy boss (no seed)");
    else snprintf(out[n++], 80, "Treasure map: none chosen");
    uint64_t bs = rd64(BT_RANDOM), bm = rd64(BT_RANDOM + 8), bi = rd64(BT_RANDOM + 16);
    if (bm) {
        bt_follow(bs, bm, bi);
        snprintf(out[n++], 80, "Battle & alchemy (seed B): %08X %08X", (uint32_t)(bs >> 32), (uint32_t)bs);
        snprintf(out[n++], 80, "  moved %lld steps; next alchemy roll %d", g_bt_steps, bt_max(bs, bm, bi, 10000) / 100);
    }
    uint64_t base = rd64(GAMESTATE + 0x3e8), now = os_ticks();
    if (base && now && now >= base) snprintf(out[n++], 80, "Chest timer: %llu s", (unsigned long long)((now - base) * 64 / 33513982ull));
    return n;
}

const uint8_t* seed_info_draw(int ww, int wh, int* rect) {
    rect[0] = rect[1] = rect[2] = rect[3] = 0;
    if (!g_on || !text_ready()) return NULL;
    char l[6][80]; int n = lines(l);
    if (!n) return NULL;
    char key[600]; size_t kw = 0;
    for (int i = 0; i < n; i++) kw += (size_t)snprintf(key + kw, sizeof key - kw, "%s|", l[i]);
    if (!strcmp(key, g_last) && ww == g_ww && wh == g_wh) { memcpy(rect, g_rect, sizeof g_rect); return NULL; }   /* (as drawn) */
    float px = wh * 0.022f; if (px < 13) px = 13; if (px > 26) px = 26;
    int pad = (int)(px * 0.5f), lh = (int)(px * 1.25f), m = (int)(wh / 96.0f + 0.5f); if (m < 2) m = 2;
    int pw = 0;
    for (int i = 0; i < n; i++) { int w = text_width(px, l[i]); if (w > pw) pw = w; }
    pw += 2 * pad; int ph = n * lh + 2 * pad;
    if ((size_t)pw * ph > (size_t)g_cap) {
        free(g_rgb); free(g_out); g_cap = pw * ph;
        g_rgb = malloc((size_t)g_cap * 4); g_out = malloc((size_t)g_cap * 4);
        if (!g_rgb || !g_out) { g_cap = 0; return NULL; }
    }
    LW = pw; LH = ph;
    const uint32_t BG = 0x0E1428, EDGE = 0x6A7CB8, TXT = 0xE6ECFF;
    for (int i = 0; i < pw * ph; i++) g_rgb[i] = BG;
    for (int i = 0; i < n; i++) text_draw(g_rgb, pw, ph, pad, pad + i * lh, px, TXT, l[i]);
    for (int i = 0; i < pw * ph; i++) {
        int x = i % pw, y = i / pw, edge = !x || !y || x == pw - 1 || y == ph - 1;
        uint32_t c = edge ? EDGE : g_rgb[i];
        g_out[i * 4] = (uint8_t)(c >> 16); g_out[i * 4 + 1] = (uint8_t)(c >> 8); g_out[i * 4 + 2] = (uint8_t)c;
        g_out[i * 4 + 3] = edge ? 230 : g_rgb[i] == BG ? 190 : 255;
    }
    g_rect[0] = ww - m - pw; g_rect[1] = m; g_rect[2] = pw; g_rect[3] = ph;
    memcpy(rect, g_rect, sizeof g_rect);
    snprintf(g_last, sizeof g_last, "%s", key); g_ww = ww; g_wh = wh;
    return g_out;
}

void seed_info_layer_size(int* w, int* h) { *w = LW; *h = LH; }
