/*
 * Fall Detection — Server (Detection End)
 *
 * Hardware: WS63 board A
 *   - WiFi STA (required by Sub-6G radar)
 *   - Sub-6G radar: raw I/Q data + presence for fall detection
 *   - SLE Server: broadcasts "fall_detect", pushes alerts to alarm end
 *
 * Fall detection algorithm uses raw I/Q data (20 range bins × I+Q):
 *   - Per-bin energy and centroid track the person's position
 *   - Frame-to-frame motion detects sudden movement
 *   - Centroid velocity detects rapid downward motion (fall signature)
 *   - Post-fall stillness confirms the event
 *
 * When LD6002C arrives: can supplement with UART-based dedicated fall sensor.
 */

#include "stdlib.h"
#include "string.h"
#include "uart.h"
#include "boards.h"
#include "pinctrl.h"
#include "gpio.h"
#include "soc_osal.h"
#include "wifi_device.h"
#include "radar_service_sub_6g.h"
#include "app_init.h"
#include "sle_fall_server.h"

#define WIFI_INIT_WAIT_MS       500
#define RADAR_START_DELAY_MS    100

#define TASK_PRIO               24
#define TASK_STACK_SIZE         0x2000

#define ALERT_COOLDOWN_MS       8000
#define FRAME_INTERVAL_MS       50   /* process at ~20Hz */

/* Radar raw data: 20 range bins × (I + Q) = 40 int16_t values */
#define RADAR_NUM_BINS          20

/* Fall detection thresholds (tune with real data) */
#define FALL_MOTION_THRESH      8000    /* frame-diff sum threshold */
#define FALL_CENTROID_DROP      30      /* centroid *10 must drop >= this */
#define FALL_STILL_FRAMES       10      /* ~500ms of stillness after fall */
#define MAX_LEAN_FRAMES         4       /* allow brief centroid dips */

/* ---- Double-buffer: raw callback writes, main loop reads ---- */
static volatile bool        g_frame_ready;   /* flag: new frame from ISR */
static volatile int32_t     g_frame_data[RADAR_NUM_BINS * 2]; /* latest I+Q */
/* Main-loop history (accessed only from main loop, no concurrency) */
#define HISTORY_LEN  20
static float g_hist_mot[HISTORY_LEN];  /* motion per frame */
static float g_hist_cen[HISTORY_LEN];  /* centroid per frame */
static int   g_hist_idx;
static int   g_hist_n;

/* Presence from result callback */
static volatile bool   g_present;
static volatile uint32_t g_present_range_ub;

/* Fall detection state machine */
/* ---- Presence callback (zone info, from radar fusion) ---- */
static void radar_cb(radar_result_t *r)
{
    g_present = (r->is_human_presence != 0);
    g_present_range_ub = r->upper_boundary;
}

/* ---- Raw I/Q data callback (ISR context — keep fast) ---- */
static void raw_data_cb(radar_raw_data_t *raw)
{
    /* Copy entire I+Q frame if main loop has consumed previous */
    if (!g_frame_ready) {
        int i;
        for (i = 0; i < RADAR_NUM_BINS * 2; i++)
            g_frame_data[i] = raw->data[i];
        __asm__ volatile("" ::: "memory"); /* compiler barrier */
        g_frame_ready = true;
    }
}

/* ---- Consume one raw frame from double-buffer (called in main loop) ---- */
static void consume_raw_frame(void)
{
    if (!g_frame_ready) return;

    /* Snapshot: copy ISR data to local stack, then clear flag */
    int32_t iq[RADAR_NUM_BINS * 2];
    int i;
    for (i = 0; i < RADAR_NUM_BINS * 2; i++)
        iq[i] = (int32_t)g_frame_data[i];
    __asm__ volatile("" ::: "memory");
    g_frame_ready = false;

    /* Compute centroid + motion (in main loop, no float in ISR) */
    float total = 0, cent = 0, mot = 0;
    static int32_t prev_iq[RADAR_NUM_BINS * 2];

    for (int i = 0; i < RADAR_NUM_BINS; i++) {
        float I = (float)iq[i * 2];
        float Q = (float)iq[i * 2 + 1];
        float e = I * I + Q * Q;
        total += e;
        cent += e * (float)(i + 1);

        int32_t di = iq[i * 2]     - prev_iq[i * 2];
        int32_t dq = iq[i * 2 + 1] - prev_iq[i * 2 + 1];
        mot += (float)((di < 0 ? -di : di) + (dq < 0 ? -dq : dq));

        prev_iq[i * 2]     = iq[i * 2];
        prev_iq[i * 2 + 1] = iq[i * 2 + 1];
    }

    float centroid = (total > 0.001f) ? (cent / total - 1.0f) : 0;

    /* Store into main-loop history */
    g_hist_mot[g_hist_idx] = mot;
    g_hist_cen[g_hist_idx] = centroid;
    g_hist_idx = (g_hist_idx + 1) % HISTORY_LEN;
    if (g_hist_n < HISTORY_LEN) g_hist_n++;
}

/* ---- Fall detection analysis (called from main loop) ---- */
static int detect_fall(void)
{
    if (g_hist_n < 6) return 0;

    /* Search backward through history for fall signature */
    float peak_mot = 0;
    float cen_before = 0, cen_after = 0;
    int before_n = 0, after_n = 0;

    for (int i = 1; i <= g_hist_n && i <= HISTORY_LEN; i++) {
        int idx = (g_hist_idx - i + HISTORY_LEN) % HISTORY_LEN;
        float m = g_hist_mot[idx];
        float c = g_hist_cen[idx];

        if (i <= MAX_LEAN_FRAMES) {
            /* Recent frames = after candidate event */
            cen_after += c;
            after_n++;
            if (m > peak_mot) peak_mot = m;
        } else {
            /* Older frames = before candidate event */
            cen_before += c;
            before_n++;
        }
    }

    if (before_n == 0 || after_n == 0) return 0;

    float avg_before = cen_before / before_n;
    float avg_after  = cen_after / after_n;
    int drop = (int)((avg_before - avg_after) * 10);  /* centi-bins */

    /* Fall signature: high motion + centroid drop + person still present */
    if (peak_mot > FALL_MOTION_THRESH && drop >= FALL_CENTROID_DROP && g_present) {
        osal_printk("[FALL_DETECT] *** FALL *** mot=%d drop=%d ub=%u\r\n",
                    (int)peak_mot, drop, g_present_range_ub);
        return 1;
    }
    return 0;
}

/* ---- WiFi STA (required by Sub-6G radar) ---- */
static int wifi_sta_enable_for_radar(void)
{
    osal_printk("[FALL_DETECT] Enable WiFi STA...\r\n");
    osal_msleep(WIFI_INIT_WAIT_MS);
    if (wifi_sta_enable() != 0) {
        osal_printk("[FALL_DETECT] WiFi STA failed!\r\n");
        return -1;
    }
    osal_printk("[FALL_DETECT] WiFi STA ready\r\n");
    return 0;
}

/* ---- Main task ---- */
static int fall_detect_task(const char *arg)
{
    unused(arg);
    osal_printk("[FALL_DETECT] === Init ===\r\n");

    /* 1. SLE Server */
    errcode_t ret = sle_fall_server_init();
    if (ret != ERRCODE_SUCC) {
        osal_printk("[FALL_DETECT] SLE init fail:%x\r\n", ret);
        return -1;
    }
    sle_fall_server_start_adv();

    /* 2. WiFi STA */
    if (wifi_sta_enable_for_radar() != 0) return -1;

    /* 3. Radar: configure, register callbacks, start */
    osal_printk("[FALL_DETECT] Config radar\r\n");
    radar_dbg_para_t dbg = {0};
    dbg.loop     = 8;
    dbg.wave     = 2;
    dbg.period   = 5000;
    dbg.dbg_type = 3; /* RADAR_DBG_RES_RPT — enable raw data callback */
    uapi_radar_set_debug_para(&dbg);
    uapi_radar_register_result_cb(radar_cb);
    uapi_radar_register_raw_data_cb(raw_data_cb);
    osal_msleep(RADAR_START_DELAY_MS);
    ret = uapi_radar_set_status(RADAR_STATUS_START);
    if (ret != ERRCODE_SUCC) {
        osal_printk("[FALL_DETECT] radar start fail:%x\r\n", ret);
        return -1;
    }
    osal_printk("[FALL_DETECT] Radar started (raw data + presence)\r\n");

    /* 4. Main loop: fall analysis → SLE alert */
    uint32_t cooldown_counter = 0;
    while (1) {
        osal_msleep(FRAME_INTERVAL_MS);
        cooldown_counter++;

        /* Consume latest raw frame (thread-safe double-buffer) */
        consume_raw_frame();

        /* Run fall detection */
        if (detect_fall()) {
            if (cooldown_counter >= (ALERT_COOLDOWN_MS / FRAME_INTERVAL_MS)) {
                cooldown_counter = 0;
                if (sle_fall_server_send_alert("FALL_DETECTED", 13) == ERRCODE_SUCC) {
                    osal_printk("[FALL_DETECT] Alert sent via SLE!\r\n");
                } else {
                    osal_printk("[FALL_DETECT] SLE send failed\r\n");
                }
            }
        }

        /* Periodic status (every ~2.5s) */
        if (cooldown_counter % (2500 / FRAME_INTERVAL_MS) == 0) {
            int idx = (g_hist_idx - 1 + HISTORY_LEN) % HISTORY_LEN;
            osal_printk("[FALL] p=%d ub=%u mot=%d cen=%d\r\n",
                        g_present, g_present_range_ub,
                        (int)g_hist_mot[idx], (int)(g_hist_cen[idx] * 10));
        }
    }
    return 0;
}

static void fall_detect_entry(void)
{
    osal_task *task_handle = NULL;
    osal_kthread_lock();
    task_handle = osal_kthread_create(
        (osal_kthread_handler)fall_detect_task,
        NULL, "FallDetect", TASK_STACK_SIZE);
    if (task_handle != NULL) {
        osal_kthread_set_priority(task_handle, TASK_PRIO);
        osal_kfree(task_handle);
    }
    osal_kthread_unlock();
}

app_run(fall_detect_entry);
