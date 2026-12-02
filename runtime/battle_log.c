/* Battle log (Mods > Battle log, off by default): every line the game shows in
 * the current battle ("Riastea casts Crack!", "Does 126 points of damage to
 * the gramarye gruffon.", ...) in order, the last ones in a panel in the top
 * right corner (the enemy info panel takes its place while Examine is open);
 * it starts empty with each battle. battle_log.ini sets how many lines the
 * panel shows, and keep_file = 1 also writes every battle to battle_log.txt
 * (both in the mods folder next to the game), with the date and time.
 *
 * The lines are the game's own, read as it shows them (nothing about the game
 * is kept in this project): the text system's message object, the word at
 * 0x0210781C (the same in the USA and the European version), holds the
 * message being shown at +0x2EA8 as the game's text (UTF-8 letters, <'e> and
 * the like for the others), each line ended by the bytes 01 FF. In a battle
 * (overlay 0 in memory) only the battle's lines are shown there. Read once a
 * frame: a new message (one that differs from the last) adds its lines.
 * See dq9_rom_modding, docs/code/battle.md. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "battle_log.h"
#include "nds.h"
#include "romfs.h"
#include "text.h"

uint64_t overlays_loaded_mask(void);          /* dispatch.c: bit n = overlay n is in memory */

#define GAMESTATE 0x020F33D8u
#define MSG_OBJ 0x0210781Cu                   /* the text system's message object */
#define MSG_TEXT 0x2EA8u                      /* its message, as shown */
#define MSG_MAX 600

static int g_on = 1;
static int g_lines = 10, g_file = 0;          /* battle_log.ini */
static char g_file_path[1024] = "battle_log.txt";

void battle_log_set(int on) { g_on = on; }
const char* battle_log_file(void) { return g_file_path; }

static const char* const INI_TEXT =
    "# DQIX battle log (Mods > Battle log): the lines the game shows in battles, in order.\n"
    "# How many of the last lines the panel in the top right corner shows (0: no panel)\n"
    "lines = %d\n"
    "# Also write every battle to battle_log.txt (next to this file), with the date and time: 1 or 0 (0: only the current battle, in the panel)\n"
    "keep_file = %d\n";

void battle_log_load(const char* path) {
    {   /* battle_log.txt in the ini's folder */
        const char* sl = strrchr(path, '/'); const char* bs = strrchr(path, '\\'); if (bs > sl) sl = bs;
        int n = sl ? (int)(sl - path + 1) : 0;
        snprintf(g_file_path, sizeof g_file_path, "%.*sbattle_log.txt", n, path);
    }
    FILE* f = fopen(path, "r");
    if (!f) {                                                   /* not there yet: write it with the defaults */
        f = fopen(path, "w");
        if (f) { fprintf(f, INI_TEXT, g_lines, g_file); fclose(f); }
        return;
    }
    char line[256];
    int has_keep = 0;
    while (fgets(line, sizeof line, f)) {
        char key[64], val[64];
        if (line[0] == '#' || sscanf(line, " %63[a-z_] = %63s", key, val) != 2) continue;
        int v = atoi(val); if (v < 0) v = 0;
        if (!strcmp(key, "lines")) g_lines = v > 40 ? 40 : v;
        else if (!strcmp(key, "keep_file")) { g_file = v != 0; has_keep = 1; }   /* (not "file": the first version wrote file = 1) */
    }
    fclose(f);
    if (!has_keep) {                                            /* the first version's file: written again with keep_file */
        f = fopen(path, "w");
        if (f) { fprintf(f, INI_TEXT, g_lines, g_file); fclose(f); }
    }
}

/* ---------------------------------------------------------------- the game's memory */
static int valid(uint32_t a) { return (a >> 22) == (0x02000000u >> 22); }
static uint8_t r8(uint32_t a) { return g_main_ram[(a - 0x02000000u) & (MAIN_RAM_SIZE - 1)]; }
static uint32_t r32(uint32_t a) { return (uint32_t)r8(a) | (uint32_t)r8(a + 1) << 8 | (uint32_t)r8(a + 2) << 16 | (uint32_t)r8(a + 3) << 24; }

static int in_battle(void) { return (overlays_loaded_mask() & 1) && valid(r32(GAMESTATE + 8)); }

/* the message being shown, as the game holds it (up to the first 0) */
static void message(char* out, int cap) {
    out[0] = 0;
    uint32_t o = r32(MSG_OBJ);
    if (!valid(o)) return;
    int n = 0;
    for (; n < cap - 1; n++) { uint8_t c = r8(o + MSG_TEXT + (uint32_t)n); if (!c) break; out[n] = (char)c; }
    out[n] = 0;
}

/* ---------------------------------------------------------------- the lines */
#define N_KEEP 64                                               /* this battle's last lines, for the panel */
static char g_keep[N_KEEP][256];
static int g_n, g_battle, g_changed = 1;
static char g_last[MSG_MAX];                                    /* the last message read */
static char g_before[MSG_MAX];                                  /* the last message before this battle (not its own) */

/* keep_file = 1: the battle's lines collected here and written to battle_log.txt when it ends
 * (no file opened during a battle) */
static char* g_pending; static size_t g_pend_n, g_pend_cap;
static void file_line(const char* s, int heading) {
    if (!g_file) return;
    char tmp[300];
    if (heading) {
        time_t t = time(NULL); struct tm* tm = localtime(&t); char d[64] = "";
        if (tm) strftime(d, sizeof d, "%Y-%m-%d %H:%M:%S", tm);
        snprintf(tmp, sizeof tmp, "\n=== %s ===\n", d);
    } else snprintf(tmp, sizeof tmp, "%s\n", s);
    size_t n = strlen(tmp);
    if (g_pend_n + n + 1 > g_pend_cap) {
        size_t cap = g_pend_cap ? g_pend_cap * 2 : 4096;
        while (cap < g_pend_n + n + 1) cap *= 2;
        char* p = realloc(g_pending, cap);
        if (!p) return;
        g_pending = p; g_pend_cap = cap;
    }
    memcpy(g_pending + g_pend_n, tmp, n + 1); g_pend_n += n;
}
static void file_flush(void) {
    if (!g_pend_n) return;
    FILE* f = fopen(g_file_path, "a");
    if (f) { fwrite(g_pending, 1, g_pend_n, f); fclose(f); }
    g_pend_n = 0;
}
void battle_log_save(void) { file_flush(); }

static void add(const char* s) {
    if (g_n == N_KEEP) { memmove(g_keep[0], g_keep[1], sizeof g_keep[0] * (N_KEEP - 1)); g_n--; }
    snprintf(g_keep[g_n++], sizeof g_keep[0], "%s", s);
    g_changed = 1;
    file_line(s, 0);
    static int log = -1; if (log < 0) log = getenv("DQIX_BATTLELOG") != NULL;   /* tests */
    if (log) fprintf(stderr, "battlelog f%llu %s\n", (unsigned long long)g_frame, s);
}

/* A message's lines: ended by 01 FF (any byte under 32 before an FF) or a line break, the game's letters made
 * UTF-8; a line that doesn't end a sentence was wrapped by the game and goes on in the next one. */
static void add_message(const char* m) {
    char raw[MSG_MAX]; int n = 0;
    for (const char* p = m;; p++) {
        int end = !*p || ((unsigned char)*p < 32 && (unsigned char)p[1] == 0xFF) || *p == '\n';
        if (!end) { if ((unsigned char)*p >= 32 && (unsigned char)*p != 0xFF && n < MSG_MAX - 1) raw[n++] = *p; continue; }
        raw[n] = 0;
        if (*p && n && !strchr(".!?:\"", raw[n - 1])) {           /* a sentence the game wrapped onto the next line: joined */
            if (n < MSG_MAX - 1) raw[n++] = ' ';
            if ((unsigned char)p[1] == 0xFF) p++;
            continue;
        }
        if (n) {
            char out[256]; decode_name(raw, out, sizeof out);
            int blank = 1; for (const char* q = out; *q; q++) if (*q != ' ') { blank = 0; break; }
            if (!blank) add(out);
        }
        n = 0;
        if (!*p) break;
        if ((unsigned char)p[1] == 0xFF) p++;
    }
}

void battle_log_frame(void) {
    if (!g_on || !g_rom) return;
    char m[MSG_MAX]; message(m, sizeof m);
    if (!in_battle()) {
        if (g_battle) { g_battle = 0; g_changed = 1; file_flush(); }
        snprintf(g_before, sizeof g_before, "%s", m);
        return;
    }
    if (!g_battle) {                                            /* a battle starts */
        g_battle = 1; g_n = 0; g_changed = 1;
        file_line(NULL, 1);
        snprintf(g_last, sizeof g_last, "%s", g_before);        /* what was shown before isn't this battle's */
    }
    if (strcmp(m, g_last)) {
        snprintf(g_last, sizeof g_last, "%s", m);
        if (m[0]) add_message(m);
    }
}

/* ---------------------------------------------------------------- the panel */
static uint32_t* g_rgb; static uint8_t* g_a; static uint8_t* g_out;
static int g_cap, LW, LH, g_rect[4], g_shown, g_ww, g_wh;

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

/* the panel's title in the game's language (1 English, 2 French, 3 German, 4 Italian, 5 Spanish) */
static const char* title(void) {
    int l = g_fw_language;
    if (g_rom_size >= 16 && g_rom[15] == 'E' && (l == 3 || l == 4)) l = 1;
    switch (l) {
    case 2: return "Journal de combat";
    case 3: return "Kampfprotokoll";
    case 4: return "Registro di battaglia";
    case 5: return "Registro de combate";
    default: return "Battle log";
    }
}

const uint8_t* battle_log_draw(int ww, int wh, int* rect) {
    rect[0] = rect[1] = rect[2] = rect[3] = 0;
    if (!g_on || !g_lines || !g_battle || !g_n || !text_ready()) { g_shown = 0; return NULL; }
    if (g_shown && !g_changed && ww == g_ww && wh == g_wh) { memcpy(rect, g_rect, sizeof g_rect); return NULL; }

    float px = wh * 0.022f; if (px < 13) px = 13; if (px > 26) px = 26;
    int m = (int)(px * 0.9f), pad = (int)(px * 0.55f);
    int pw = (int)(px * 24); if (pw > ww * 2 / 5) pw = ww * 2 / 5; if (pw < 240) pw = 240;
    int maxh = wh / 2; if (maxh < 120) maxh = 120;
    const uint32_t BG = 0x0E1428, EDGE = 0x5A6CA8, GREY = 0x9AA3BE;
    int tw = pw - 2 * pad;
    /* the last lines that fit (each wrapped), measured first, newest at the bottom */
    int first = g_n - g_lines; if (first < 0) first = 0;
    int lh = (int)(px * 1.25f), avail = maxh - 2 * pad - lh - pad / 2, used = 0;
    for (int i = g_n - 1; i >= first; i--) {
        int w = text_width(px, g_keep[i]), rows = w <= tw ? 1 : (w + tw - 1) / tw + 1;   /* (wrapping can take a row more) */
        if (used + rows * lh > avail) { first = i + 1; break; }
        used += rows * lh;
    }
    {   /* only as tall as that (the layer is cleared and sent to the GPU row by row) */
        int h = 2 * pad + lh + pad / 2 + used + 2;
        if (h < maxh) maxh = h;
    }
    if (!grow(pw, maxh)) return NULL;
    fill(0, 0, pw, maxh, BG, 190);
    int y = pad;
    text_draw(g_rgb, LW, LH, pad, y, px * 0.8f, GREY, title());
    y += lh;
    fill(pad, y, tw, 1, 0x34406A, 255); y += pad / 2;
    for (int i = first; i < g_n && y < maxh - lh; i++) {
        int age = g_n - 1 - i;                                  /* the newest white, the older ones fainter */
        uint32_t c = age == 0 ? 0xFFFFFF : age < 3 ? 0xD8DCEA : 0xA9B0C8;
        y = text_wrap(g_rgb, LW, LH, pad, y, tw, px, c, g_keep[i]);
    }
    int ph = y + pad; if (ph > maxh) ph = maxh;
    for (int i = 0; i < pw; i++) { g_rgb[i] = EDGE; g_a[i] = 230; g_rgb[(ph - 1) * LW + i] = EDGE; g_a[(ph - 1) * LW + i] = 230; }
    for (int j = 0; j < ph; j++) { g_rgb[j * LW] = EDGE; g_a[j * LW] = 230; g_rgb[j * LW + pw - 1] = EDGE; g_a[j * LW + pw - 1] = 230; }
    for (int i = 0; i < pw * ph; i++) {
        uint32_t c = g_rgb[i];
        g_out[i * 4] = (uint8_t)(c >> 16); g_out[i * 4 + 1] = (uint8_t)(c >> 8); g_out[i * 4 + 2] = (uint8_t)c; g_out[i * 4 + 3] = g_a[i];
    }
    LH = ph;
    g_rect[0] = ww - m - pw; g_rect[1] = m; g_rect[2] = pw; g_rect[3] = ph;
    memcpy(rect, g_rect, sizeof g_rect);
    g_shown = 1; g_changed = 0; g_ww = ww; g_wh = wh;
    return g_out;
}

void battle_log_layer_size(int* w, int* h) { *w = LW; *h = LH; }
