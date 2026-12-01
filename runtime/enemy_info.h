/* Enemy info (Mods > Enemy info in battles): the enemies' HP and MP, weaknesses
 * and resistances in a panel during battles, learned by defeating them. */
#pragma once
#include <stdint.h>

/* on: shown at all; defeats_for_all: how many defeats of a monster show everything
 * (HP and MP after a quarter, the elements after half). */
void enemy_info_set(int on, int defeats_for_all);
/* Its layer for a window ww x wh: RGBA rows top-down, or NULL if unchanged; rect gets
 * where it goes (x, y, w, h in window pixels; w 0: not shown). */
const uint8_t* enemy_info_draw(int ww, int wh, int* rect);
void enemy_info_layer_size(int* w, int* h);
void enemy_info_log(void);                  /* tests: DQIX_ENEMYINFO=1 prints it once a second */
