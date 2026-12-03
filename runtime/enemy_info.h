/* Enemy info (Mods > Enemy info in battles): the enemies' HP and MP, weaknesses
 * and resistances in a panel during battles (while Examine is open), learned by trying
 * elements and status effects on them (or by defeating them). */
#pragma once
#include <stdint.h>

void enemy_info_set(int on);                /* shown at all (Mods > Enemy info in battles) */
/* enemy_info.ini (mods/ next to the game): the defeats before HP and MP show, whether it shows
 * only while Examine is open, the reveal_all cheat; written with the defaults if missing. Also
 * reads enemy_info_learned.txt (what is known of each monster) from the same folder. */
void enemy_info_load(const char* path);
/* Its layer for a window ww x wh: RGBA rows top-down, or NULL if unchanged; rect gets
 * where it goes (x, y, w, h in window pixels; w 0: not shown). */
/* The panel (in the top right corner) stays right of this x, in window pixels: the right edge of the
 * small screen in the top left corner (widescreen), or of the left screen (side by side); 0: none. */
void enemy_info_left(int x);
const uint8_t* enemy_info_draw(int ww, int wh, int* rect);
void enemy_info_layer_size(int* w, int* h);
void enemy_info_frame(void);              /* once a frame: notes the drops of a battle just won */
/* For cheat menus built into the game (such as DQIX Enhanced AR): show everything of every monster, as
 * enemy_info.ini's reveal_all = 1. Once a frame: 1 while the cheat is on, 0 while it is off. A cheat menu
 * can find this header with __has_include("enemy_info.h") and call it only then. */
#define ENEMY_INFO_CHEAT_REVEAL 1
void enemy_info_cheat_reveal(int on);
struct Cpu; void enemy_info_damage(const struct Cpu* c);   /* from cheats.c's wrap_damage: the damage code's arguments */
void enemy_info_save(void);               /* writes enemy_info_learned.txt now if something changed */
void enemy_info_log(void);                  /* tests: DQIX_ENEMYINFO=1 prints it once a second */
