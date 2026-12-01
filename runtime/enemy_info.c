/* Enemy info (Mods > Enemy info in battles): a panel during battles with each
 * enemy's HP and MP, its weaknesses and resistances to the elements and to
 * status effects, while the battle's Examine message is open (or always, if
 * chosen). What it shows grows with how often that monster has been defeated
 * (the Defeated Monster List's count): enemy_info.ini sets how many defeats
 * show the HP and MP, the elements and the status effects.
 * Nothing about the monsters is kept in this project: everything comes from
 * the player's ROM and the game's memory.
 *
 * The ROM (see dq9_rom_modding, docs/formats/monsters.md):
 *   data/prm/mon_btldata.nat: a word (bits 0-11 the number of monsters), then
 *     132 bytes a monster: +0 its ID (bits 0-11), +92 HP, MP, attack, defence,
 *     agility (halfwords), +108 22 resistances, each the percent of the damage
 *     or the effect it takes (100 as usual, 125 weak, 50 half, 0 immune):
 *     fire, ice, wind, blast, earth, dark, light, non-elemental (always 100,
 *     not shown), Dazzle, Snooze, Whack, Drain Magic, Fuddle, Fizzle, Stun, Poison, Paralysis, Blunt,
 *     Sap, Decelerate, Spooky Aura, Charm.
 *   data/prm/mon_data.gp2, mon_data_<lang>.nat: a word (the number), then 28
 *     bytes a monster: +0 the offset of its name in the texts that follow,
 *     +8 its ID, +16 its number in the Defeated Monster List.
 * The game's memory (the same in the USA and the European version):
 *   GameState 0x020F33D8: +8 the game objects (cheats.c); a monster in a
 *     battle: flags 0x80 and not 0x800, +2 its ID, +0x138 its current stats
 *     (HP, MP, max HP, max MP).
 *   GameState + 0x75F0: the Defeated Monster List, a word a monster in the
 *     list's order: bits 0-9 how often it was defeated.
 *   0x02184290 (overlay 0, the battle): the battle menu; +0x1a8 its command
 *     cursor (0 Fight, 1 Examine, 2 Flee, 3 Misc.), +0x349 bit 0x40 while a
 *     battle message is open (Examine's among them). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "enemy_info.h"
#include "nds.h"
#include "romfs.h"
#include "text.h"

uint64_t overlays_loaded_mask(void);          /* dispatch.c: bit n = overlay n is in memory */

static int g_on = 1;
static int g_need_hp = 1, g_need_el = 1, g_need_st = 1, g_always;   /* enemy_info.ini */

void enemy_info_set(int on) { g_on = on; }

static const char* const INI_TEXT =
    "# DQIX enemy info (Mods > Enemy info in battles): the panel with the enemies' HP, weaknesses and resistances.\n"
    "# How many times a monster must have been defeated (the Defeated Monster List's count) before each part shows:\n"
    "defeats_hp_mp = %d\n"
    "defeats_elements = %d\n"
    "defeats_status = %d\n"
    "# When it shows: examine (while the battle's Examine message is open) or always (the whole battle)\n"
    "show = %s\n";

void enemy_info_load(const char* path) {
    FILE* f = fopen(path, "r");
    if (!f) {                                                   /* not there yet: write it with the defaults */
        f = fopen(path, "w");
        if (f) { fprintf(f, INI_TEXT, g_need_hp, g_need_el, g_need_st, g_always ? "always" : "examine"); fclose(f); }
        return;
    }
    char line[256];
    while (fgets(line, sizeof line, f)) {
        char key[64], val[64];
        if (line[0] == '#' || sscanf(line, " %63[a-z_] = %63s", key, val) != 2) continue;
        int v = atoi(val); if (v < 0) v = 0;
        if (!strcmp(key, "defeats_hp_mp")) g_need_hp = v;
        else if (!strcmp(key, "defeats_elements")) g_need_el = v;
        else if (!strcmp(key, "defeats_status")) g_need_st = v;
        else if (!strcmp(key, "show")) g_always = !strcmp(val, "always");
    }
    fclose(f);
}

/* ---------------------------------------------------------------- the game's memory */
static int valid(uint32_t a) { return (a >> 22) == (0x02000000u >> 22); }
static const uint8_t* ram(uint32_t a) { return g_main_ram + ((a - 0x02000000u) & (MAIN_RAM_SIZE - 1)); }
static uint32_t r32(uint32_t a) { const uint8_t* p = ram(a); return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint32_t r16(uint32_t a) { const uint8_t* p = ram(a); return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
#define GAMESTATE 0x020F33D8u
#define N_OBJ 0xE9
#define DEFEATED (GAMESTATE + 0x75F0u)
#define BATTLE_MENU 0x02184290u

/* The battle's Examine message is open: the command cursor on Examine and a message shown. */
static int examining(void) {
    uint32_t m = r32(BATTLE_MENU);
    if (!valid(m)) return 0;
    return ram(m + 0x1A8)[0] == 1 && (ram(m + 0x349)[0] & 0x40);
}

/* ---------------------------------------------------------------- the ROM's monster data */
#define MAX_ID 1024
#define N_RES 22
typedef struct { char name[64]; uint8_t res[N_RES]; uint16_t list; uint8_t have; } Mon;
static Mon* g_mon;
static int g_mon_lang = -1;

static uint32_t rd32(const uint8_t* p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint32_t rd16(const uint8_t* p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }

static void load(int language) {
    static const char* const CODE[] = { "en", "en", "fr", "de", "it", "es" };
    if (language < 1 || language > 5) language = 1;
    if (g_rom_size >= 16 && g_rom[15] == 'E' && (language == 3 || language == 4)) language = 1;   /* the USA game: English, French, Spanish */
    if (g_mon && g_mon_lang == language) return;
    if (!g_mon) g_mon = calloc(MAX_ID, sizeof(Mon));
    if (!g_mon) return;
    memset(g_mon, 0, MAX_ID * sizeof(Mon));
    g_mon_lang = language;
    uint32_t blen;
    const uint8_t* b = rom_file("data/prm/mon_btldata.nat", &blen);
    if (b && blen >= 4) {
        uint32_t n = rd32(b) & 0xFFF;
        for (uint32_t i = 0; i < n && 4 + 132 * (i + 1) <= blen; i++) {
            const uint8_t* r = b + 4 + 132 * i;
            uint32_t id = rd16(r) & 0xFFF;
            if (id && id < MAX_ID && !g_mon[id].have) { memcpy(g_mon[id].res, r + 108, N_RES); g_mon[id].have = 1; }
        }
    }
    uint32_t glen, len;
    const uint8_t* g = rom_file("data/prm/mon_data.gp2", &glen);
    char file[32]; snprintf(file, sizeof file, "mon_data_%s.nat", CODE[language]);
    uint8_t* d = g ? gpc_file(g, glen, file, &len) : NULL;
    if (!d && g) d = gpc_file(g, glen, "mon_data_en.nat", &len);
    if (d && len >= 4) {
        uint32_t n = rd32(d) & 0xFFF, pool = 4 + 28 * n;
        for (uint32_t i = 0; i < n && pool <= len; i++) {
            const uint8_t* r = d + 4 + 28 * i;
            uint32_t id = rd16(r + 8) & 0xFFF, a = rd32(r);
            if (!id || id >= MAX_ID || g_mon[id].name[0]) continue;
            g_mon[id].list = (uint16_t)rd16(r + 16);
            if (pool + a < len && memchr(d + pool + a, 0, len - pool - a)) decode_name((const char*)d + pool + a, g_mon[id].name, sizeof g_mon[id].name);
        }
    }
    free(d);
}


/* ---------------------------------------------------------------- the panel's words, in the game's language */
/* The elements', status effects' and HP/MP words are the game's own (its battle lines, descriptions
 * and the spells' names, see dq9_rom_modding data/battle_terms.csv); Stun has no spell of its own,
 * so its words are a choice; the rest of the panel's lines are this project's. */
typedef struct {
    const char* cell[7];                        /* the element cells (short) */
    const char* st[N_RES];                      /* the status effects (7..21) */
    const char *hp, *mp, *legend, *immune, *imm, *none, *unknown, *defeated, *notyet1, *notyet;
    const char* count;                          /* the defeats, in each monster's top right corner */
} Words;
static const Words W_EN = {
    { "Fire", "Ice", "Wind", "Blast", "Earth", "Dark", "Light" },
    { [7] = NULL, "Dazzle", "Snooze", "Whack", "Drain Magic", "Fuddle", "Fizzle", "Stun", "Poison", "Paralysis", "Blunt", "Sap", "Decelerate", "Spooky Aura", "Charm" },
    "HP", "MP", "\xc3\x97 what it takes: \xc3\x97" "1 as usual, \xc3\x97" "0.5 half, \xc3\x97" "2 double, \xc3\x97" "0 immune", "immune", "imm.",
    "Status effects: no resistance", "Status effects: ?", "Defeated %d of %d times: more to learn",
    "Not defeated yet: defeat it once to learn about it", "Not defeated yet: defeat it %d times to learn about it",
    "defeated %d",
};
static const Words W_DE = {
    { "Feuer", "Eis", "Wind", "Explos.", "Erde", "Dunkel", "Licht" },
    { [7] = NULL, "Fata Morgana", "G\xc3\xa4hn", "Wupp", "Magieentzug", "Wirrwarr", "\xc3\x84tsch", "Bet\xc3\xa4ubung", "Gift", "L\xc3\xa4hmung", "Flau", "Schw\xc3\xa4" "chung", "Verlangsamung", "Unheimliche Aura", "Charme" },
    "LP", "MP", "\xc3\x97 was es abbekommt: \xc3\x97" "1 normal, \xc3\x97" "0.5 halb, \xc3\x97" "2 doppelt, \xc3\x97" "0 immun", "immun", "imm.",
    "Statuseffekte: kein Widerstand", "Statuseffekte: ?", "%d von %d Mal besiegt: es gibt noch mehr zu erfahren",
    "Noch nicht besiegt: einmal besiegen, um mehr zu erfahren", "Noch nicht besiegt: %d-mal besiegen, um mehr zu erfahren",
    "%d\xc3\x97 besiegt",
};
static const Words W_FR = {
    { "Feu", "Glace", "Vent", "Explos.", "Terre", "T\xc3\xa9n\xc3\xa8" "b.", "Lumi\xc3\xa8re" },
    { [7] = NULL, "Illusion", "Torpeur", "Kill", "Aspirmagie", "Confusion", "Antimagie", "\xc3\x89tourdissement", "Poison", "Paralysie", "Ramollo", "Alt\xc3\xa9ration", "D\xc3\xa9" "c\xc3\xa9l\xc3\xa9ro", "Aura de peur", "Charme" },
    "PV", "PM", "\xc3\x97 ce qu'il subit : \xc3\x97" "1 normal, \xc3\x97" "0.5 moiti\xc3\xa9, \xc3\x97" "2 double, \xc3\x97" "0 immunis\xc3\xa9", "immunis\xc3\xa9", "imm.",
    "Alt\xc3\xa9rations : aucune r\xc3\xa9sistance", "Alt\xc3\xa9rations : ?", "Vaincu %d fois sur %d : il reste \xc3\xa0 apprendre",
    "Jamais vaincu : battez-le une fois pour en savoir plus", "Jamais vaincu : battez-le %d fois pour en savoir plus",
    "vaincu %d fois",
};
static const Words W_ES = {
    { "Fuego", "Hielo", "Viento", "Explos.", "Tierra", "Oscur.", "Luz" },
    { [7] = NULL, "Enga\xc3\xb1o ilusorio", "Sue\xc3\xb1o", "Muerte", "Absorci\xc3\xb3n de magia", "Confusi\xc3\xb3n", "Negaci\xc3\xb3n m\xc3\xa1gica", "Aturdimiento", "Veneno", "Par\xc3\xa1lisis", "Alicaimiento", "Debilitaci\xc3\xb3n", "Decelerar", "Aura espeluznante", "Encanto" },
    "PV", "PM", "\xc3\x97 lo que recibe: \xc3\x97" "1 normal, \xc3\x97" "0.5 la mitad, \xc3\x97" "2 el doble, \xc3\x97" "0 inmune", "inmune", "inm.",
    "Estados: sin resistencia", "Estados: ?", "Derrotado %d de %d veces: a\xc3\xban queda por saber",
    "A\xc3\xban no derrotado: derr\xc3\xb3talo una vez para saber m\xc3\xa1s", "A\xc3\xban no derrotado: derr\xc3\xb3talo %d veces para saber m\xc3\xa1s",
    "derrotado %d veces",
};
static const Words W_IT = {
    { "Fuoco", "Ghiaccio", "Vento", "Esplos.", "Terra", "Oscur.", "Luce" },
    { [7] = NULL, "Illusyo", "Ninnananna", "Morte istantanea", "Rubamagia", "Caos", "Contromagia", "Stordimento", "Veleno", "Paralisi", "Calattacco", "Debilis", "Velocimeno", "Aura mostruosa", "Charme" },
    "PV", "PM", "\xc3\x97 quanto subisce: \xc3\x97" "1 normale, \xc3\x97" "0.5 met\xc3\xa0, \xc3\x97" "2 doppio, \xc3\x97" "0 immune", "immune", "imm.",
    "Stati: nessuna resistenza", "Stati: ?", "Sconfitto %d volte su %d: c'\xc3\xa8 altro da scoprire",
    "Mai sconfitto: sconfiggilo una volta per saperne di pi\xc3\xb9", "Mai sconfitto: sconfiggilo %d volte per saperne di pi\xc3\xb9",
    "sconfitto %d volte",
};
/* g_mon_lang: 1 English, 2 French, 3 German, 4 Italian, 5 Spanish (the game's own numbers) */
static const Words* words(void) {
    switch (g_mon_lang) { case 2: return &W_FR; case 3: return &W_DE; case 4: return &W_IT; case 5: return &W_ES; default: return &W_EN; }
}

/* ---------------------------------------------------------------- the battle */
static const char* const RES_NAME[N_RES] = {
    "Fire", "Ice", "Wind", "Blast", "Earth", "Dark", "Light", NULL, "Dazzle", "Snooze",
    "Whack", "Drain Magic", "Fuddle", "Fizzle", "Stun", "Poison", "Paralysis", "Blunt", "Sap", "Decelerate", "Spooky Aura", "Charm",
};

typedef struct { int id, n, hp[8], maxhp[8], mp, maxmp; } Group;

static int collect(Group* gr, int max) {
    int ng = 0;
    for (int i = 4; i < N_OBJ; i++) {
        uint32_t o = r32(GAMESTATE + 8 + 4 * i);
        if (!valid(o)) continue;
        uint32_t fl = r16(o);
        if (!(fl & 0x80) || (fl & 0x800)) continue;            /* in the battle, not the party */
        uint32_t c = r32(o + 0x138);
        if (!valid(c) || !r16(c)) continue;                     /* defeated */
        int id = (int)(r16(o + 2) & 0xFFF), k;
        for (k = 0; k < ng && gr[k].id != id; k++) {}
        if (k == ng) { if (ng == max) continue; memset(&gr[ng], 0, sizeof gr[ng]); gr[ng].id = id; ng++; }
        if (gr[k].n < 8) { gr[k].hp[gr[k].n] = (int)r16(c); gr[k].maxhp[gr[k].n] = (int)r16(c + 4); gr[k].n++; }
        gr[k].mp = (int)r16(c + 2); gr[k].maxmp = (int)r16(c + 6);
    }
    return ng;
}

static int defeats(int id) {
    if (!g_mon || id <= 0 || id >= MAX_ID || !g_mon[id].list) return 0;
    return (int)(r32(DEFEATED + 4u * (g_mon[id].list - 1u)) & 0x3FF);
}

/* One kind (0 weak, 1 resists, 2 immune) over a range of resistances, grouped by how much:
 * "Weak +50%: Blast" or "Resists 50%: Dazzle, Snooze · 25%: Fuddle, Fizzle"; "" if none. */
static void res_line(char* out, size_t cap, const char* label, const uint8_t* res, int from, int to, int kind) {
    size_t o = 0; int groups = 0, done[N_RES] = { 0 };
    out[0] = 0;
    for (;;) {
        int best = -1;                                          /* the strongest value not listed yet */
        for (int k = from; k <= to; k++) {
            if (!RES_NAME[k] || done[k]) continue;
            int v = res[k];
            int fits = kind == 0 ? v > 100 : kind == 1 ? (v < 100 && v > 0) : v == 0;
            if (!fits) { done[k] = 1; continue; }
            if (best < 0 || (kind == 0 ? v > res[best] : v < res[best])) best = k;
        }
        if (best < 0) break;
        int v = res[best], w;
        if (kind == 0) w = snprintf(out + o, cap - o, "%s+%d%%: ", groups ? "  \xc2\xb7  " : label, v - 100);
        else if (kind == 1) w = snprintf(out + o, cap - o, "%s%d%%: ", groups ? "  \xc2\xb7  " : label, 100 - v);
        else w = snprintf(out + o, cap - o, "%s", label);
        if (w < 0 || (size_t)w >= cap - o) break;
        o += (size_t)w;
        int first = 1;
        for (int k = from; k <= to; k++) {
            if (!RES_NAME[k] || done[k] || res[k] != v) continue;
            done[k] = 1;
            w = snprintf(out + o, cap - o, "%s%s", first ? "" : ", ", RES_NAME[k]);
            if (w < 0 || (size_t)w >= cap - o) return;
            o += (size_t)w; first = 0;
        }
        groups++;
        if (kind == 2) break;
    }
}

/* Colours for a resistance value: weak red (brighter the weaker), resists light blue to
 * purple (darker the stronger), immune gold, normal grey; fg the text and frame, bg the cell. */
static void res_colors(int v, uint32_t* fg, uint32_t* bg) {
    if (v > 150)      { *fg = 0xFF5A5A; *bg = 0x3A1218; }
    else if (v > 100) { *fg = 0xFF9A88; *bg = 0x2E161C; }
    else if (v == 0)  { *fg = 0xF8D860; *bg = 0x2E2A10; }
    else if (v <= 25) { *fg = 0xC2A8FF; *bg = 0x241A50; }
    else if (v <= 50) { *fg = 0x78B8FF; *bg = 0x14305A; }
    else if (v < 100) { *fg = 0xA8DCFF; *bg = 0x162C40; }
    else              { *fg = 0x7A84A8; *bg = 0x161D36; }
}
/* The factor the game multiplies the damage or the effect's chance by: "×1.5", "×0.5", "×0" (immune),
 * "×1" (as usual); the value is the percent taken (100 as usual). */
static void res_value(int v, char* out, size_t cap, int pct) {
    (void)pct;
    if (v % 100 == 0) snprintf(out, cap, "\xc3\x97%d", v / 100);
    else if (v % 10 == 0) snprintf(out, cap, "\xc3\x97%d.%d", v / 100, v / 10 % 10);
    else snprintf(out, cap, "\xc3\x97%d.%02d", v / 100, v % 100);
}

/* ---------------------------------------------------------------- the panel */
static uint32_t* g_rgb; static uint8_t* g_a; static uint8_t* g_out;
static int g_cap, LW, LH, g_rect[4], g_shown;
static char g_sig[2048];

static int grow(int w, int h) {
    if ((size_t)w * h > (size_t)g_cap) {
        free(g_rgb); free(g_a); free(g_out);
        g_cap = w * h; g_rgb = malloc((size_t)g_cap * 4); g_a = malloc((size_t)g_cap); g_out = malloc((size_t)g_cap * 4);
        if (!g_rgb || !g_a || !g_out) { g_cap = 0; return 0; }
    }
    LW = w; LH = h;
    return 1;
}
static void fill(int x, int y, int w, int h, uint32_t c, int a) {
    for (int j = y < 0 ? 0 : y; j < y + h && j < LH; j++)
        for (int i = x < 0 ? 0 : x; i < x + w && i < LW; i++) { g_rgb[j * LW + i] = c; g_a[j * LW + i] = (uint8_t)a; }
}

/* Text drawn into g_rgb: the alpha where letters were drawn becomes solid. */
static int line(int x, int y, int max_w, float px, uint32_t c, const char* s) {
    int y2 = text_wrap(g_rgb, LW, LH, x, y, max_w, px, c, s);
    return y2;
}

const uint8_t* enemy_info_draw(int ww, int wh, int* rect) {
    rect[0] = rect[1] = rect[2] = rect[3] = 0;
    if (!g_on || !g_rom || !text_ready() || !(overlays_loaded_mask() & 1) || !valid(r32(GAMESTATE + 8))) { g_shown = 0; return NULL; }
    if (!g_always && !examining()) { g_shown = 0; return NULL; }
    load(g_fw_language);
    if (!g_mon) return NULL;
    const Words* L = words();
    Group gr[8];
    int ng = collect(gr, 8);
    if (!ng) { g_shown = 0; return NULL; }

    /* what it would show: if nothing changed (nor the window's size), the old layer stays */
    char sig[2048]; size_t so = (size_t)snprintf(sig, sizeof sig, "%d %d %d %d %d|", ww, wh, g_need_hp, g_need_el, g_need_st);
    for (int k = 0; k < ng && so < sizeof sig - 64; k++) {
        so += (size_t)snprintf(sig + so, sizeof sig - so, "%d:%d:%d:%d", gr[k].id, defeats(gr[k].id), gr[k].mp, gr[k].n);
        for (int j = 0; j < gr[k].n && so < sizeof sig - 16; j++) so += (size_t)snprintf(sig + so, sizeof sig - so, ",%d", gr[k].hp[j]);
        if (so < sizeof sig - 2) sig[so++] = '|', sig[so] = 0;
    }
    if (g_shown && !strcmp(sig, g_sig)) { memcpy(rect, g_rect, sizeof g_rect); return NULL; }

    float px = wh * 0.026f; if (px < 15) px = 15; if (px > 30) px = 30;
    float sp = px * 0.82f, cp = px * 0.72f;                    /* the smaller lines, the element cells */
    int m = (int)(px * 0.8f), pad = (int)(px * 0.6f);
    int pw = (int)(px * 21); if (pw > ww * 2 / 5) pw = ww * 2 / 5; if (pw < 260) pw = 260;
    int maxh = wh - 2 * m; if (maxh < 100) maxh = 100;
    if (!grow(pw, maxh)) return NULL;
    const uint32_t BG = 0x0E1428, EDGE = 0x5A6CA8, WHITE = 0xFFFFFF, GREY = 0x9AA3BE, SOFT = 0xC8CEE0;
    fill(0, 0, pw, maxh, BG, 210);
    int y = pad, tw = pw - 2 * pad;
    y = line(pad, y, tw, cp, GREY, L->legend);
    for (int k = 0; k < ng && y < maxh - (int)(px * 2); k++) {
        const Mon* mo = gr[k].id < MAX_ID ? &g_mon[gr[k].id] : NULL;
        int d = defeats(gr[k].id);
        int know_hp = d >= g_need_hp, know_el = d >= g_need_el, know_st = d >= g_need_st;
        int need = g_need_hp > g_need_el ? g_need_hp : g_need_el; if (g_need_st > need) need = g_need_st;
        char t[512];
        y += pad / 2; fill(pad, y, tw, 1, 0x34406A, 255); y += pad / 2;
        {   /* the name, and in the top right corner how often it was defeated */
            char c[48]; snprintf(c, sizeof c, L->count, d);
            int cw = text_width(cp, c);
            text_draw(g_rgb, LW, LH, pad + tw - cw, y + (int)(px - cp) / 2, cp, GREY, c);
            snprintf(t, sizeof t, gr[k].n > 1 ? "%s  \xc3\x97%d" : "%s", mo && mo->name[0] ? mo->name : "?", gr[k].n);
            y = line(pad, y, tw - cw - pad, px, WHITE, t);
        }
        if (!mo || !mo->have) { y = line(pad, y, tw, sp, GREY, "(not in the ROM's monster data)"); continue; }
        if (know_hp) {
            size_t o = 0; t[0] = 0;
            for (int j = 0; j < gr[k].n; j++)
                o += (size_t)snprintf(t + o, sizeof t - o, "%s%s%s%d/%d", j ? "   " : L->hp, j ? "" : " ", gr[k].n > 1 ? (char[]){ (char)('A' + j), ' ', 0 } : "", gr[k].hp[j], gr[k].maxhp[j]);
            if (gr[k].maxmp) snprintf(t + o, sizeof t - o, "     %s %d/%d", L->mp, gr[k].mp, gr[k].maxmp);
            y = line(pad, y, tw, sp, SOFT, t);
        } else {                                                /* not learned yet: the same line with ? */
            size_t o = 0; t[0] = 0;
            for (int j = 0; j < gr[k].n; j++)
                o += (size_t)snprintf(t + o, sizeof t - o, "%s%s%s?/?", j ? "   " : L->hp, j ? "" : " ", gr[k].n > 1 ? (char[]){ (char)('A' + j), ' ', 0 } : "");
            snprintf(t + o, sizeof t - o, "     %s ?/?", L->mp);
            y = line(pad, y, tw, sp, GREY, t);
        }
        {                                          /* the elements: 7 cells in a fixed order */
            int gap = (int)(px * 0.2f); if (gap < 2) gap = 2;
            int cw = (tw - 6 * gap) / 7, ch = (int)(cp * 2.5f);
            y += pad / 3;
            for (int e = 0; e < 7; e++) {
                int v = mo->res[e], x = pad + e * (cw + gap);
                uint32_t fg, bg; res_colors(v, &fg, &bg);
                if (!know_el) { fg = 0x5E6788; bg = 0x121831; }  /* not learned yet: grey cells with ? */
                fill(x, y, cw, ch, bg, 235);
                fill(x, y, cw, 1, fg, 160); fill(x, y + ch - 1, cw, 1, fg, 160); fill(x, y, 1, ch, fg, 160); fill(x + cw - 1, y, 1, ch, fg, 160);
                char nm[16]; snprintf(nm, sizeof nm, "%s", L->cell[e]);
                while (strlen(nm) > 2 && text_width(cp, nm) > cw - 4) nm[strlen(nm) - 1] = 0;   /* too narrow: shortened */
                text_draw(g_rgb, LW, LH, x + (cw - text_width(cp, nm)) / 2, y + (int)(cp * 0.15f), cp, fg, nm);
                char vt[16]; res_value(v, vt, sizeof vt, 0);
                if (!know_el) snprintf(vt, sizeof vt, "?");
                text_draw(g_rgb, LW, LH, x + (cw - text_width(cp, vt)) / 2, y + (int)(cp * 1.25f), cp, fg, vt);
            }
            y += ch + pad / 2;
        }
        if (know_st) {                                          /* the status effects: a row per strength */
            int done[N_RES] = { 0 }, any = 0, lw = text_width(sp, "\xc3\x97" "0.25") + pad;
            for (;;) {
                int best = -1;
                for (int e = 7; e < N_RES; e++) {
                    if (!RES_NAME[e] || done[e] || mo->res[e] == 100) continue;
                    int v = mo->res[e], b = best < 0 ? 0 : mo->res[best];
                    /* immune first, then the strongest resistance, then the weaknesses (strongest first) */
                    int rank = v == 0 ? 0 : v < 100 ? 1 + v : 1000 - v, brank = best < 0 ? 99999 : (b == 0 ? 0 : b < 100 ? 1 + b : 1000 - b);
                    if (rank < brank) best = e;
                }
                if (best < 0) break;
                int v = mo->res[best];
                size_t o = 0; t[0] = 0;
                for (int e = 7; e < N_RES; e++) {
                    if (!RES_NAME[e] || done[e] || mo->res[e] != v) continue;
                    done[e] = 1;
                    o += (size_t)snprintf(t + o, sizeof t - o, "%s%s", o ? ", " : "", L->st[e]);
                    if (o >= sizeof t - 32) break;
                }
                uint32_t fg, bg; res_colors(v, &fg, &bg); (void)bg;
                char vt[16]; res_value(v, vt, sizeof vt, 1);
                text_draw(g_rgb, LW, LH, pad, y, sp, fg, vt);
                y = line(pad + lw, y, tw - lw, sp, WHITE, t);
                any = 1;
            }
            if (!any) y = line(pad, y, tw, sp, GREY, L->none);
        } else {                                                /* not learned yet */
            int lw = text_width(sp, "\xc3\x97" "0.25") + pad;
            text_draw(g_rgb, LW, LH, pad, y, sp, GREY, "?");
            y = line(pad + lw, y, tw - lw, sp, GREY, L->unknown);
        }
        if (d < need) {
            if (d) snprintf(t, sizeof t, L->defeated, d, need);
            else if (need == 1) snprintf(t, sizeof t, "%s", L->notyet1);
            else snprintf(t, sizeof t, L->notyet, need);
            y = line(pad, y, tw, cp, GREY, t);
        }
    }
    int ph = y + pad; if (ph > maxh) ph = maxh;
    /* the frame, then the layer cut to its height (rows are LW wide, so the first ph rows are it) */
    for (int i = 0; i < pw; i++) { g_rgb[i] = EDGE; g_a[i] = 230; g_rgb[(ph - 1) * LW + i] = EDGE; g_a[(ph - 1) * LW + i] = 230; }
    for (int j = 0; j < ph; j++) { g_rgb[j * LW] = EDGE; g_a[j * LW] = 230; g_rgb[j * LW + pw - 1] = EDGE; g_a[j * LW + pw - 1] = 230; }
    for (int i = 0; i < pw * ph; i++) {
        uint32_t c = g_rgb[i];
        g_out[i * 4] = (uint8_t)(c >> 16); g_out[i * 4 + 1] = (uint8_t)(c >> 8); g_out[i * 4 + 2] = (uint8_t)c; g_out[i * 4 + 3] = g_a[i];
    }
    LH = ph;
    g_rect[0] = ww - m - pw; g_rect[1] = m; g_rect[2] = pw; g_rect[3] = ph;
    memcpy(rect, g_rect, sizeof g_rect);
    strcpy(g_sig, sig); g_shown = 1;
    return g_out;
}

void enemy_info_layer_size(int* w, int* h) { *w = LW; *h = LH; }

/* Tests (DQIX_ENEMYINFO=1): what the panel would say, as text, once a second while a battle runs. */
void enemy_info_log(void) {
    static int on = -1; static int tick;
    if (on < 0) on = getenv("DQIX_ENEMYINFO") != NULL;
    if (!on || ++tick % 30 || !g_rom || !(overlays_loaded_mask() & 1) || !valid(r32(GAMESTATE + 8))) return;
    load(g_fw_language);
    if (!g_mon) return;
    Group gr[8]; int ng = collect(gr, 8);
    for (int k = 0; k < ng; k++) {
        const Mon* mo = gr[k].id < MAX_ID ? &g_mon[gr[k].id] : NULL;
        char w[256], r[256], i[256], sw[256], sr[256], si[256];
        if (!mo) continue;
        res_line(w, sizeof w, "weak ", mo->res, 0, 6, 0); res_line(r, sizeof r, "resists ", mo->res, 0, 6, 1); res_line(i, sizeof i, "immune ", mo->res, 0, 6, 2);
        res_line(sw, sizeof sw, "s-weak ", mo->res, 7, N_RES - 1, 0); res_line(sr, sizeof sr, "s-resists ", mo->res, 7, N_RES - 1, 1); res_line(si, sizeof si, "s-immune ", mo->res, 7, N_RES - 1, 2);
        fprintf(stderr, "enemyinfo f%llu examine %d id %d \"%s\" x%d HP %d/%d defeated %d list %d | %s | %s | %s | %s | %s | %s\n", (unsigned long long)g_frame, examining(),
                gr[k].id, mo->name, gr[k].n, gr[k].hp[0], gr[k].maxhp[0], defeats(gr[k].id), mo->list, w, r, i, sw, sr, si);
    }
}
