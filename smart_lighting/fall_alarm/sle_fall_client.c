/*
 * SLE Fall Detection Client - Implementation
 *
 * Flow: init → enable_sle → scan for "fall_detect" server
 *       → connect → pair → exchange MTU → discover service
 *       → receive notifications → invoke alert_cb
 */
#include "common_def.h"
#include "securec.h"
#include "string.h"
#include "soc_osal.h"
#include "sle_errcode.h"
#include "sle_connection_manager.h"
#include "sle_device_discovery.h"
#include "sle_ssap_client.h"
#include "sle_fall_client.h"

#define SLE_LOG             "[SLE_FALL_CLIENT]"
#define SERVER_NAME         "fall_detect"

static sle_addr_t   g_server_addr;
static uint16_t     g_conn_id;
static ssapc_write_param_t g_write_param;
static sle_fall_alert_cb_t g_alert_cb;

/* Forward decl */
static void sle_uart_start_scan(void);

/* ---- Scan callbacks ---- */
static void seek_result_cbk(sle_seek_result_info_t *info)
{
    if (info == NULL) return;
    osal_printk("%s scan found: %s\r\n", SLE_LOG, info->data);
    if (strstr((const char *)info->data, SERVER_NAME)) {
        memcpy_s(&g_server_addr, sizeof(sle_addr_t), &info->addr, sizeof(sle_addr_t));
        sle_stop_seek();
    }
}

static void seek_disable_cbk(errcode_t status)
{
    if (status == 0) {
        osal_printk("%s seek disabled, connecting...\r\n", SLE_LOG);
        sle_remove_paired_remote_device(&g_server_addr);
        sle_connect_remote_device(&g_server_addr);
    }
}

/* ---- Connection callbacks ---- */
static void conn_state_changed_cbk(uint16_t conn_id, const sle_addr_t *addr,
    sle_acb_state_t conn_state, sle_pair_state_t pair_state, sle_disc_reason_t disc_reason)
{
    unused(addr);
    unused(pair_state);
    osal_printk("%s conn_state conn_id:%x state:%x disc:%x\r\n",
                SLE_LOG, conn_id, conn_state, disc_reason);
    g_conn_id = conn_id;
    if (conn_state == SLE_ACB_STATE_CONNECTED) {
        osal_printk("%s Connected to server!\r\n", SLE_LOG);
        if (pair_state == SLE_PAIR_NONE) {
            sle_pair_remote_device(&g_server_addr);
        }
    } else if (conn_state == SLE_ACB_STATE_DISCONNECTED) {
        osal_printk("%s Disconnected, re-scanning...\r\n", SLE_LOG);
        sle_uart_start_scan();
    }
}

static void pair_complete_cbk(uint16_t conn_id, const sle_addr_t *addr, errcode_t st)
{
    unused(addr);
    osal_printk("%s pair complete conn_id:%x st:%x\r\n", SLE_LOG, conn_id, st);
    if (st == 0) {
        ssap_exchange_info_t info = {0};
        info.mtu_size = 520;
        info.version  = 1;
        ssapc_exchange_info_req(0, g_conn_id, &info);
    }
}

/* ---- SSAP client callbacks ---- */
static void exchange_info_cbk(uint8_t cid, uint16_t conn_id,
    ssap_exchange_info_t *param, errcode_t st)
{
    unused(st);
    osal_printk("%s exchange_info cid:%d mtu:%d\r\n", SLE_LOG, cid, param->mtu_size);
    /* Discover services */
    ssapc_find_structure_param_t find = {0};
    find.type      = SSAP_FIND_TYPE_PROPERTY;
    find.start_hdl = 1;
    find.end_hdl   = 0xFFFF;
    ssapc_find_structure(0, conn_id, &find);
}

static void find_property_cbk(uint8_t cid, uint16_t conn_id,
    ssapc_find_property_result_t *prop, errcode_t st)
{
    unused(cid);
    unused(conn_id);
    unused(st);
    osal_printk("%s find_property handle:%d op_ind:%d\r\n",
                SLE_LOG, prop->handle, prop->operate_indication);
    g_write_param.handle = prop->handle;
    g_write_param.type   = SSAP_PROPERTY_TYPE_VALUE;
}

static void notification_cbk(uint8_t cid, uint16_t conn_id,
    ssapc_handle_value_t *data, errcode_t st)
{
    unused(cid);
    unused(conn_id);
    unused(st);
    osal_printk("%s notification: %s\r\n", SLE_LOG, data->data);
    if (g_alert_cb && data->data_len > 0) {
        g_alert_cb(data->data, data->data_len);
    }
}

/* ---- Start scanning ---- */
static void sle_uart_start_scan(void)
{
    sle_seek_param_t param = {0};
    param.own_addr_type       = 0;
    param.filter_duplicates   = 0;
    param.seek_filter_policy  = 0;
    param.seek_phys           = 1;
    param.seek_type[0]        = 1;
    param.seek_interval[0]    = 100;
    param.seek_window[0]      = 100;
    sle_set_seek_param(&param);
    sle_start_seek();
}

static void sle_enable_cbk(errcode_t status)
{
    osal_printk("%s SLE enable status:%x\r\n", SLE_LOG, status);
    sle_uart_start_scan();
}

/* ---- Public API ---- */
errcode_t sle_fall_client_init(sle_fall_alert_cb_t alert_cb)
{
    g_alert_cb = alert_cb;
    osal_msleep(1000);

    /* Register scan callbacks */
    sle_announce_seek_callbacks_t seek_cbk = {0};
    seek_cbk.sle_enable_cb    = sle_enable_cbk;
    seek_cbk.seek_result_cb   = seek_result_cbk;
    seek_cbk.seek_disable_cb  = seek_disable_cbk;
    sle_announce_seek_register_callbacks(&seek_cbk);

    /* Register connection callbacks */
    sle_connection_callbacks_t conn_cbk = {0};
    conn_cbk.connect_state_changed_cb = conn_state_changed_cbk;
    conn_cbk.pair_complete_cb         = pair_complete_cbk;
    sle_connection_register_callbacks(&conn_cbk);

    /* Register SSAP client callbacks */
    ssapc_callbacks_t ssapc_cbk = {0};
    ssapc_cbk.exchange_info_cb   = exchange_info_cbk;
    ssapc_cbk.ssapc_find_property_cbk = find_property_cbk;
    ssapc_cbk.notification_cb    = notification_cbk;
    ssapc_register_callbacks(&ssapc_cbk);

    /* Enable SLE (triggers scan in callback) */
    if (enable_sle() != ERRCODE_SUCC) {
        osal_printk("%s enable_sle fail!\r\n", SLE_LOG);
        return ERRCODE_FAIL;
    }
    osal_printk("%s init complete, scanning...\r\n", SLE_LOG);
    return ERRCODE_SUCC;
}

uint16_t sle_fall_client_is_connected(void)
{
    return (g_conn_id != 0);
}
