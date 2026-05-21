/*
 * Copyright (c) 2025. All rights reserved.
 * Description: SK6805-EC20 1-wire RGB LED driver for WS63E
 *              Connected to GPIO_05 on NearLink_DK_WS63E_V03.
 *              Timing verified against working ws2812b.c driver.
 *              Data order: GRB.
 */

#include "pinctrl.h"
#include "gpio.h"
#include "tcxo.h"
#include "platform_core.h"
#include "soc_osal.h"
#include "sk6805.h"

#define SK6805_PIN          GPIO_05

#define REG_GPIO_SET        0x44028030
#define REG_GPIO_CLR        0x44028034

/*
 * SK6805 1-wire timing (per register read ~50ns):
 *   bit 1:  H ~1000ns, L ~250ns  (20 reads H, 4 reads L)
 *   bit 0:  H ~250ns,  L ~900ns  (4 reads H,  18 reads L)
 *   reset:  L >80us
 */

static uint32_t g_reg_dummy;

static inline void bit_one(void)
{
    uapi_reg_setbit(REG_GPIO_SET, SK6805_PIN);
    for (int i = 0; i < 20; i++) {
        uapi_reg_read32(REG_GPIO_SET, g_reg_dummy);
    }
    uapi_reg_setbit(REG_GPIO_CLR, SK6805_PIN);
    for (int i = 0; i < 4; i++) {
        uapi_reg_read32(REG_GPIO_SET, g_reg_dummy);
    }
}

static inline void bit_zero(void)
{
    uapi_reg_setbit(REG_GPIO_SET, SK6805_PIN);
    for (int i = 0; i < 4; i++) {
        uapi_reg_read32(REG_GPIO_SET, g_reg_dummy);
    }
    uapi_reg_setbit(REG_GPIO_CLR, SK6805_PIN);
    for (int i = 0; i < 18; i++) {
        uapi_reg_read32(REG_GPIO_SET, g_reg_dummy);
    }
}

static void send_byte(uint8_t byte)
{
    for (int i = 0; i < 8; i++) {
        if (byte & 0x80) {
            bit_one();
        } else {
            bit_zero();
        }
        byte <<= 1;
    }
}

void sk6805_init(void)
{
    uapi_pin_set_mode(SK6805_PIN, 4);
    uapi_gpio_set_dir(SK6805_PIN, GPIO_DIRECTION_OUTPUT);
    uapi_reg_setbit(REG_GPIO_CLR, SK6805_PIN);
    uapi_tcxo_delay_us(100); /* reset: >80us low */
}

void sk6805_set_color(uint8_t red, uint8_t green, uint8_t blue, uint8_t brightness)
{
    uint32_t r = ((uint32_t)red)   * brightness / 255;
    uint32_t g = ((uint32_t)green) * brightness / 255;
    uint32_t b = ((uint32_t)blue)  * brightness / 255;

    /* SK6805 data order: GRB */
    send_byte((uint8_t)g);
    send_byte((uint8_t)r);
    send_byte((uint8_t)b);

    /* Latch: hold low >80us */
    uapi_reg_setbit(REG_GPIO_CLR, SK6805_PIN);
    uapi_tcxo_delay_us(100);
}

void sk6805_turn_off(void)
{
    /* Send GRB(0,0,0) to turn off */
    send_byte(0);
    send_byte(0);
    send_byte(0);

    /* Latch */
    uapi_reg_setbit(REG_GPIO_CLR, SK6805_PIN);
    uapi_tcxo_delay_us(100);
}
