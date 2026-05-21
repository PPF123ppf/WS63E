/*
 * Fall Detection — Client (Alarm End)
 *
 * Hardware: WS63 board B
 *   - SLE Client: scans "fall_detect" server, receives alerts
 *   - SK6805 LED: flashes red on alert
 *   - Buzzer GPIO9: sounds on alert
 *   - OLED (optional): displays status
 */

#include "stdlib.h"
#include "string.h"
#include "uart.h"
#include "boards.h"
#include "pinctrl.h"
#include "gpio.h"
#include "pwm.h"
#include "soc_osal.h"
#include "app_init.h"
#include "../sk6805.h"
#include "sle_fall_client.h"

#define TASK_PRIO               24
#define TASK_STACK_SIZE         0x1200

#define BUZZER_PIN              9
#define PWM_CHANNEL             1
#define PWM_GROUP               1

/* Police-style red-blue strobe */
#define STROBE_COUNT             8
#define STROBE_FAST_MS           80
#define STROBE_SLOW_MS           300

static volatile bool g_alert_active;

static void led_red(void)  { sk6805_set_color(255, 0, 0, 255); }
static void led_blue(void) { sk6805_set_color(0, 0, 255, 255); }
static void led_off(void)  { sk6805_turn_off(); }

static void buzzer_on(void)
{
    pwm_config_t cfg = {20000, 10000, 0xFF, 0xFF, false};
    uapi_pin_set_mode(BUZZER_PIN, 1);
    uapi_pwm_init();
    uapi_pwm_open(PWM_CHANNEL, &cfg);
    uint8_t ch = PWM_CHANNEL;
    uapi_pwm_set_group(PWM_GROUP, &ch, 1);
    uapi_pwm_start(PWM_GROUP);
}

static void buzzer_off(void)
{
    uapi_pwm_close(PWM_CHANNEL);
    uapi_pwm_deinit();
}

/* Called when SLE alert received */
static void on_fall_alert(const uint8_t *data, uint16_t len)
{
    if (strncmp((const char *)data, "FALL_DETECTED", len) == 0) {
        osal_printk("[FALL_ALARM] *** FALL DETECTED! ***\r\n");
        g_alert_active = true;
    }
}

static void run_alert_sequence(void)
{
    osal_printk("[FALL_ALARM] Alert strobe start\r\n");
    buzzer_on();

    /* Phase 1: fast red-blue strobe */
    for (int i = 0; i < STROBE_COUNT; i++) {
        led_red();   osal_msleep(STROBE_FAST_MS);
        led_blue();  osal_msleep(STROBE_FAST_MS);
    }
    /* Phase 2: slow red pulses */
    for (int i = 0; i < 4; i++) {
        led_red();   osal_msleep(STROBE_SLOW_MS);
        led_off();   osal_msleep(STROBE_SLOW_MS);
    }

    led_off();
    buzzer_off();
    g_alert_active = false;
    osal_printk("[FALL_ALARM] Alert strobe done\r\n");
}

static int fall_alarm_task(const char *arg)
{
    unused(arg);
    osal_printk("[FALL_ALARM] === Init ===\r\n");

    /* Init LED and buzzer */
    sk6805_init();
    led_off();
    uapi_pin_set_mode(BUZZER_PIN, 1);

    /* Init SLE client */
    errcode_t ret = sle_fall_client_init(on_fall_alert);
    if (ret != ERRCODE_SUCC) {
        osal_printk("[FALL_ALARM] SLE init fail:%x\r\n", ret);
        return -1;
    }
    osal_printk("[FALL_ALARM] Waiting for fall alerts...\r\n");

    while (1) {
        osal_msleep(200);
        if (g_alert_active) {
            run_alert_sequence();
        }
    }
    return 0;
}

static void fall_alarm_entry(void)
{
    osal_task *task_handle = NULL;
    osal_kthread_lock();
    task_handle = osal_kthread_create(
        (osal_kthread_handler)fall_alarm_task,
        NULL, "FallAlarm", TASK_STACK_SIZE);
    if (task_handle != NULL) {
        osal_kthread_set_priority(task_handle, TASK_PRIO);
        osal_kfree(task_handle);
    }
    osal_kthread_unlock();
}

app_run(fall_alarm_entry);
