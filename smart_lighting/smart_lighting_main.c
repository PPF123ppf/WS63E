/* Server: fall_detect_main.c + sle_fall_server.c */

#include <stdint.h>
#include "errcode.h"
errcode_t sle_fall_server_init(void);
errcode_t sle_fall_server_send_alert(const char *msg, uint16_t len);
uint16_t sle_fall_server_is_connected(void);

/* === fall_detect_main.c (with fixes) === */
#include "stdlib.h"
#include "uart.h"
#include "boards.h"
#include "pinctrl.h"
#include "gpio.h"
#include "soc_osal.h"
#include "wifi_device.h"
#include "radar_service_sub_6g.h"
#include "app_init.h"
#include "sk6805.h"

#define TASK_PRIO        24
#define TASK_STACK       0x2000
#define WIFI_WAIT_MS     5000
#define RADAR_WAIT_MS    200

static volatile bool g_present;

static void radar_cb(radar_result_t *r) {
    g_present = (r->is_human_presence != 0);
    if (g_present) osal_printk("[FALL] Person detected\r\n");
}

static int task(const char *arg) {
    unused(arg);
    osal_printk("[FALL] Init\r\n");
    sk6805_init();
    osal_msleep(WIFI_WAIT_MS);
    osal_printk("[FALL] Enabling WiFi STA\r\n");
    wifi_sta_enable();
    osal_msleep(RADAR_WAIT_MS);
    osal_printk("[FALL] Config radar\r\n");

    radar_dbg_para_t dbg = {0}; dbg.loop=8; dbg.wave=2; dbg.period=5000;
    uapi_radar_set_debug_para(&dbg);
    radar_sel_para_t sel = {0}; sel.material=2; sel.fusion_track=1; sel.fusion_ai=1;
    uapi_radar_select_alg_para(&sel);
    radar_alg_para_t alg = {0}; alg.d_th_1m=32; alg.d_th_2m=27; alg.p_th=30; alg.t_th_1m=13; alg.t_th_2m=26; alg.b_th_ratio=50; alg.b_th_cnt=15; alg.a_th=70;
    uapi_radar_set_alg_para(&alg, 0);
    uapi_radar_register_result_cb(radar_cb);
    uapi_radar_set_status(RADAR_STATUS_START);
    osal_printk("[FALL] Radar started\r\n");

    sle_fall_server_init();

    while (1) {
        osal_msleep(100);
        if (g_present) {
            if (sle_fall_server_send_alert("FALL_DETECTED", 13) == ERRCODE_SUCC)
                osal_printk("[FALL] SLE alert sent\r\n");
        }
    }
    return 0;
}

static void entry(void) {
    osal_kthread_lock();
    osal_task *h = osal_kthread_create((osal_kthread_handler)task, 0, "FallDetect", TASK_STACK);
    if (h) { osal_kthread_set_priority(h, TASK_PRIO); osal_kfree(h); }
    osal_kthread_unlock();
}
app_run(entry);

/* === sle_fall_server.c === */
/*
 * SLE Fall Detection Server - Implementation
 *
 * GATT service: UUID 0x2222 (Fall Alert Service)
 * Property:    UUID 0x2323 (Notify — server → client push)
 *
 * Flow: enable_sle → register callbacks → add service → start advertising
 *       → client connects → send alert via ssaps_notify_indicate
 */
#include "common_def.h"
#include "securec.h"
#include "soc_osal.h"
#include "sle_errcode.h"
#include "sle_connection_manager.h"
#include "sle_device_discovery.h"
#include "sle_ssap_server.h"
#include "sle_fall_server.h"

#define SLE_LOG             "[SLE_FALL_SERVER]"

#define UUID_LEN_2          2
#define UUID_INDEX          14
#define SLE_ADV_HANDLE      1
#define SLE_ADV_CHANNEL_MAP_DEFAULT 0x07

/* ---- GATT handles ---- */
static uint8_t  g_server_id;
static uint16_t g_service_handle;
static uint16_t g_property_handle;
static uint16_t g_conn_hdl;
static uint16_t g_pair_hdl;

/* ---- UUID base (standard HiSilicon base) ---- */
static const uint8_t g_uuid_base[16] = {
    0x37, 0xBE, 0xA8, 0x80, 0xFC, 0x70, 0x11, 0xEA,
    0xB7, 0x20, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
};

/* Service UUID = 0x2222, Property UUID = 0x2323 */
#define FALL_SERVICE_UUID   0x2222
#define FALL_ALERT_UUID     0x2323

static uint8_t g_property_value[8];

/* ---- UUID helpers ---- */
static void uuid_set_base(sle_uuid_t *out)
{
    if (memcpy_s(out->uuid, sizeof(out->uuid), g_uuid_base, sizeof(g_uuid_base)) == EOK)
        out->len = UUID_LEN_2;
}

static void uuid_set_u2(uint16_t u2, sle_uuid_t *out)
{
    uuid_set_base(out);
    out->len = UUID_LEN_2;
    out->uuid[UUID_INDEX]     = (uint8_t)(u2 & 0xFF);
    out->uuid[UUID_INDEX + 1] = (uint8_t)(u2 >> 8);
}

/* ---- SSAP server callbacks ---- */
static void add_service_cbk(uint8_t sid, sle_uuid_t *uuid, uint16_t hdl, errcode_t st)
{
    unused(uuid);
    osal_printk("%s add_service sid:%x hdl:%x st:%x\r\n", SLE_LOG, sid, hdl, st);
}

static void add_property_cbk(uint8_t sid, sle_uuid_t *uuid, uint16_t svc_hdl,
                             uint16_t hdl, errcode_t st)
{
    unused(uuid);
    unused(svc_hdl);
    osal_printk("%s add_property sid:%x hdl:%x st:%x\r\n", SLE_LOG, sid, hdl, st);
    g_property_handle = hdl;
}

static void start_service_cbk(uint8_t sid, uint16_t hdl, errcode_t st)
{
    osal_printk("%s start_service sid:%x hdl:%x st:%x\r\n", SLE_LOG, sid, hdl, st);
}

/* ---- Connection callbacks ---- */
static void conn_state_changed_cbk(uint16_t conn_id, const sle_addr_t *addr,
    sle_acb_state_t conn_state, sle_pair_state_t pair_state, sle_disc_reason_t disc_reason)
{
    unused(addr);
    unused(pair_state);
    osal_printk("%s conn_state conn_id:%x state:%x pair:%x disc:%x\r\n",
                SLE_LOG, conn_id, conn_state, pair_state, disc_reason);
    if (conn_state == SLE_ACB_STATE_CONNECTED) {
        g_conn_hdl = conn_id;
        osal_printk("%s Client connected!\r\n", SLE_LOG);
    } else if (conn_state == SLE_ACB_STATE_DISCONNECTED) {
        g_conn_hdl = 0;
        g_pair_hdl = 0;
        osal_printk("%s Client disconnected, restart advertising\r\n", SLE_LOG);
        sle_start_announce(SLE_ADV_HANDLE);
    }
}

static void pair_complete_cbk(uint16_t conn_id, const sle_addr_t *addr, errcode_t st)
{
    unused(addr);
    osal_printk("%s pair_complete conn_id:%x st:%x\r\n", SLE_LOG, conn_id, st);
    g_pair_hdl = conn_id + 1;
}

/* ---- Register all callbacks ---- */
static errcode_t register_all_cbks(void)
{
    /* SSAP server callbacks */
    ssaps_callbacks_t ssaps_cbk = {0};
    ssaps_cbk.add_service_cb     = add_service_cbk;
    ssaps_cbk.add_property_cb    = add_property_cbk;
    ssaps_cbk.start_service_cb   = start_service_cbk;
    errcode_t ret = ssaps_register_callbacks(&ssaps_cbk);
    if (ret != ERRCODE_SLE_SUCCESS) {
        osal_printk("%s ssaps_register_callbacks fail:%x\r\n", SLE_LOG, ret);
        return ret;
    }

    /* Connection callbacks */
    sle_connection_callbacks_t conn_cbk = {0};
    conn_cbk.connect_state_changed_cb = conn_state_changed_cbk;
    conn_cbk.pair_complete_cb         = pair_complete_cbk;
    ret = sle_connection_register_callbacks(&conn_cbk);
    if (ret != ERRCODE_SLE_SUCCESS) {
        osal_printk("%s connection_register_callbacks fail:%x\r\n", SLE_LOG, ret);
        return ret;
    }

    /* Announce callbacks (lightweight) */
    sle_announce_seek_callbacks_t adv_cbk = {0};
    ret = sle_announce_seek_register_callbacks(&adv_cbk);
    if (ret != ERRCODE_SLE_SUCCESS) {
        osal_printk("%s announce_register_callbacks fail:%x\r\n", SLE_LOG, ret);
        return ret;
    }
    return ERRCODE_SLE_SUCCESS;
}

/* ---- Add GATT service + property ---- */
static errcode_t add_fall_service(void)
{
    sle_uuid_t app_uuid = {0}, svc_uuid = {0};
    app_uuid.len = sizeof(g_property_value); /* dummy app UUID */

    ssaps_register_server(&app_uuid, &g_server_id);

    /* Add service */
    uuid_set_u2(FALL_SERVICE_UUID, &svc_uuid);
    errcode_t ret = ssaps_add_service_sync(g_server_id, &svc_uuid, 1, &g_service_handle);
    if (ret != ERRCODE_SLE_SUCCESS) {
        osal_printk("%s add_service fail:%x\r\n", SLE_LOG, ret);
        return ret;
    }

    /* Add notify property */
    ssaps_property_info_t prop = {0};
    prop.permissions         = SSAP_PERMISSION_READ | SSAP_PERMISSION_WRITE;
    prop.operate_indication  = SSAP_OPERATE_INDICATION_BIT_READ | SSAP_OPERATE_INDICATION_BIT_NOTIFY;
    uuid_set_u2(FALL_ALERT_UUID, &prop.uuid);
    prop.value = g_property_value;
    ret = ssaps_add_property_sync(g_server_id, g_service_handle, &prop, &g_property_handle);
    if (ret != ERRCODE_SLE_SUCCESS) {
        osal_printk("%s add_property fail:%x\r\n", SLE_LOG, ret);
        return ret;
    }

    /* Start service */
    ret = ssaps_start_service(g_server_id, g_service_handle);
    if (ret != ERRCODE_SLE_SUCCESS) {
        osal_printk("%s start_service fail:%x\r\n", SLE_LOG, ret);
        return ret;
    }

    osal_printk("%s service started sid:%x svc:%x prop:%x\r\n",
                SLE_LOG, g_server_id, g_service_handle, g_property_handle);
    return ERRCODE_SLE_SUCCESS;
}

/* ---- Advertising ---- */
static errcode_t start_advertising(void)
{
    /* Set announce parameters */
    sle_announce_param_t param = {0};
    uint8_t local_addr[6] = {0x01, 0x02, 0x03, 0x04, 0x05, 0x06};
    param.announce_mode          = SLE_ANNOUNCE_MODE_CONNECTABLE_SCANABLE;
    param.announce_handle        = SLE_ADV_HANDLE;
    param.announce_gt_role       = SLE_ANNOUNCE_ROLE_T_CAN_NEGO;
    param.announce_level         = SLE_ANNOUNCE_LEVEL_NORMAL;
    param.announce_channel_map   = SLE_ADV_CHANNEL_MAP_DEFAULT;
    param.announce_interval_min  = 0xC8;
    param.announce_interval_max  = 0xC8;
    param.conn_interval_min      = 0x64;
    param.conn_interval_max      = 0x64;
    param.conn_max_latency       = 0x1F3;
    param.conn_supervision_timeout = 0x1F4;
    param.own_addr.type = 0;
    memcpy_s(param.own_addr.addr, 6, local_addr, 6);
    sle_set_announce_param(SLE_ADV_HANDLE, &param);

    /* Set announce data with device name */
    uint8_t adv_data[32] = {0};
    const char *name = "fall_detect";
    uint8_t name_len = 11;
    adv_data[0] = name_len + 1;
    adv_data[1] = 0x0B; /* Complete Local Name */
    memcpy_s(adv_data + 2, 30, name, name_len);

    sle_announce_data_t data = {0};
    data.announce_data     = adv_data;
    data.announce_data_len = name_len + 2;
    sle_set_announce_data(SLE_ADV_HANDLE, &data);

    errcode_t ret = sle_start_announce(SLE_ADV_HANDLE);
    if (ret != ERRCODE_SLE_SUCCESS) {
        osal_printk("%s start_announce fail:%x\r\n", SLE_LOG, ret);
        return ret;
    }
    osal_printk("%s advertising started as '%s'\r\n", SLE_LOG, name);
    return ERRCODE_SLE_SUCCESS;
}

/* ---- Public API ---- */
errcode_t sle_fall_server_init(void)
{
    if (enable_sle() != ERRCODE_SUCC) {
        osal_printk("%s enable_sle fail!\r\n", SLE_LOG);
        return ERRCODE_FAIL;
    }
    osal_printk("%s SLE enabled\r\n", SLE_LOG);

    errcode_t ret;
    ret = register_all_cbks();
    if (ret != ERRCODE_SLE_SUCCESS) return ret;

    ret = add_fall_service();
    if (ret != ERRCODE_SLE_SUCCESS) return ret;

    ret = start_advertising();
    if (ret != ERRCODE_SLE_SUCCESS) return ret;

    osal_printk("%s init complete\r\n", SLE_LOG);
    return ERRCODE_SLE_SUCCESS;
}

errcode_t sle_fall_server_send_alert(const char *msg, uint16_t len)
{
    if (g_conn_hdl == 0 || g_pair_hdl == 0) {
        return ERRCODE_FAIL; /* not connected */
    }
    ssaps_ntf_ind_t param = {0};
    uint8_t buf[64] = {0};
    param.handle     = g_property_handle;
    param.type       = SSAP_PROPERTY_TYPE_VALUE;
    param.value      = buf;
    param.value_len  = (len > 63) ? 63 : len;
    memcpy_s(param.value, 64, msg, param.value_len);

    errcode_t ret = ssaps_notify_indicate(g_server_id, g_conn_hdl, &param);
    if (ret != ERRCODE_SLE_SUCCESS) {
        osal_printk("%s send alert fail:%x\r\n", SLE_LOG, ret);
    }
    return (ret == ERRCODE_SLE_SUCCESS) ? ERRCODE_SUCC : ERRCODE_FAIL;
}

uint16_t sle_fall_server_is_connected(void)
{
    return g_pair_hdl;
}
