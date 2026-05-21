/*
 * Copyright (c) 2025. All rights reserved.
 * Description: SK6805-EC20 1-wire RGB LED driver for WS63E board
 *              Connected to GPIO 05 on NearLink_DK_WS63E_V03
 *              Protocol: compatible with WS2812B / SK6812
 */
#ifndef SK6805_H
#define SK6805_H

#include <stdint.h>

void sk6805_init(void);
void sk6805_set_color(uint8_t red, uint8_t green, uint8_t blue, uint8_t brightness);
void sk6805_turn_off(void);

#endif
