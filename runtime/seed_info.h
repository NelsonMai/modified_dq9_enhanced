/* Mods > Seeds: what decides the contents of pots, barrels and chests, in a small panel (seed_info.c). */
#pragma once
#include <stdint.h>

void seed_info_set(int on);
int  seed_info_on(void);
void seed_info_redraw(void);                /* its layer was drawn over (the battle log's): drawn again; seed B followed */
/* The panel as RGBA (NULL: nothing new to send; rect: where it is, w 0 = not shown) */
const uint8_t* seed_info_draw(int ww, int wh, int* rect);
void seed_info_layer_size(int* w, int* h);
