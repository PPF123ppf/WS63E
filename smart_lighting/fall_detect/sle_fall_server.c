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
static uint16_t g_conn_hdl  = 0xFFFF;
static uint16_t g_pair_hdl  = 0xFFFF;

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
        g_conn_hdl = 0xFFFF;
        g_pair_hdl = 0xFFFF;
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

/* ---- Announce/Seek callbacks ---- */
static void sle_enable_cbk(errcode_t status)
{
    osal_printk("%s enable cbk status:%x\r\n", SLE_LOG, status);
}

static void sle_announce_enable_cbk(uint32_t adv_id, errcode_t status)
{
    osal_printk("%s announce_enable adv_id:%x status:%x\r\n", SLE_LOG, adv_id, status);
}

static void sle_announce_disable_cbk(uint32_t adv_id, errcode_t status)
{
    osal_printk("%s announce_disable adv_id:%x status:%x\r\n", SLE_LOG, adv_id, status);
}

static void sle_announce_terminal_cbk(uint32_t adv_id)
{
    osal_printk("%s announce_terminal adv_id:%x\r\n", SLE_LOG, adv_id);
}

/* Register announce/seek callbacks — must be called before enable_sle() */
static errcode_t register_announce_cbks(void)
{
    sle_announce_seek_callbacks_t adv_cbk = {0};
    adv_cbk.sle_enable_cb       = sle_enable_cbk;
    adv_cbk.announce_enable_cb  = sle_announce_enable_cbk;
    adv_cbk.announce_disable_cb = sle_announce_disable_cbk;
    adv_cbk.announce_terminal_cb = sle_announce_terminal_cbk;
    return sle_announce_seek_register_callbacks(&adv_cbk);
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

/* ---- Advertising helpers (matching SDK sample) ---- */
struct sle_adv_common_value {
    uint8_t length;
    uint8_t type;
    uint8_t value;
};

#define SLE_ADV_DATA_LEN_MAX          251
#define SLE_ADV_DATA_TYPE_DISCOVERY_LEVEL   0x01
#define SLE_ADV_DATA_TYPE_ACCESS_MODE       0x02
#define SLE_ADV_DATA_TYPE_TX_POWER_LEVEL    0x0C
#define SLE_ADV_DATA_TYPE_COMPLETE_LOCAL_NAME 0x0B

static uint16_t build_adv_data(uint8_t *buf, uint16_t max_len)
{
    uint16_t idx = 0;
    size_t len = sizeof(struct sle_adv_common_value);

    /* Discovery level */
    struct sle_adv_common_value disc = {
        .length = len - 1,
        .type = SLE_ADV_DATA_TYPE_DISCOVERY_LEVEL,
        .value = SLE_ANNOUNCE_LEVEL_NORMAL,
    };
    memcpy_s(&buf[idx], max_len - idx, &disc, len);
    idx += (uint16_t)len;

    /* Access mode */
    struct sle_adv_common_value access = {
        .length = len - 1,
        .type = SLE_ADV_DATA_TYPE_ACCESS_MODE,
        .value = 0,
    };
    memcpy_s(&buf[idx], max_len - idx, &access, len);
    idx += (uint16_t)len;

    return idx;
}

static uint16_t build_scan_rsp_data(uint8_t *buf, uint16_t max_len)
{
    uint16_t idx = 0;
    size_t len = sizeof(struct sle_adv_common_value);

    /* TX power level */
    struct sle_adv_common_value txp = {
        .length = len - 1,
        .type = SLE_ADV_DATA_TYPE_TX_POWER_LEVEL,
        .value = 10,
    };
    memcpy_s(&buf[idx], max_len - idx, &txp, len);
    idx += (uint16_t)len;

    /* Device name */
    const char *name = "fall_detect";
    uint8_t name_len = 11;
    buf[idx++] = name_len + 1;
    buf[idx++] = SLE_ADV_DATA_TYPE_COMPLETE_LOCAL_NAME;
    memcpy_s(&buf[idx], max_len - idx, name, name_len);
    idx += name_len;

    return idx;
}

/* ---- Advertising ---- */
static errcode_t start_advertising(void)
{
    /* Set announce parameters (match SDK sample) */
    sle_announce_param_t param = {0};
    uint8_t local_addr[6] = {0x01, 0x02, 0x03, 0x04, 0x05, 0x06};
    param.announce_mode          = SLE_ANNOUNCE_MODE_CONNECTABLE_SCANABLE;
    param.announce_handle        = SLE_ADV_HANDLE;
    param.announce_gt_role       = SLE_ANNOUNCE_ROLE_T_CAN_NEGO;
    param.announce_level         = SLE_ANNOUNCE_LEVEL_NORMAL;
    param.announce_channel_map   = SLE_ADV_CHANNEL_MAP_DEFAULT;
    param.announce_interval_min  = 0xC8;
    param.announce_interval_max  = 0xC8;
    param.announce_tx_power      = 18;
    param.conn_interval_min      = 0x32;  /* 6.25ms, faster response */
    param.conn_interval_max      = 0x50;  /* 10ms */
    param.conn_max_latency       = 0x0A;  /* 10 skipped intervals max */
    param.conn_supervision_timeout = 0x3E8; /* 10s, stable supervision */
    param.own_addr.type = 0;
    memcpy_s(param.own_addr.addr, 6, local_addr, 6);
    sle_set_announce_param(SLE_ADV_HANDLE, &param);

    /* Build announce data + scan response (matching SDK sample) */
    uint8_t adv_buf[SLE_ADV_DATA_LEN_MAX] = {0};
    uint8_t rsp_buf[SLE_ADV_DATA_LEN_MAX] = {0};

    sle_announce_data_t data = {0};
    data.announce_data_len = build_adv_data(adv_buf, sizeof(adv_buf));
    data.announce_data     = adv_buf;
    data.seek_rsp_data_len = build_scan_rsp_data(rsp_buf, sizeof(rsp_buf));
    data.seek_rsp_data     = rsp_buf;
    sle_set_announce_data(SLE_ADV_HANDLE, &data);

    errcode_t ret = sle_start_announce(SLE_ADV_HANDLE);
    if (ret != ERRCODE_SLE_SUCCESS) {
        osal_printk("%s start_announce fail:%x\r\n", SLE_LOG, ret);
        return ret;
    }
    osal_printk("%s advertising started\r\n", SLE_LOG);
    return ERRCODE_SLE_SUCCESS;
}

/* ---- Public API ---- */
errcode_t sle_fall_server_init(void)
{
    /* Register announce/seek callbacks (including sle_enable_cb) before enable_sle */
    errcode_t ret = register_announce_cbks();
    if (ret != ERRCODE_SLE_SUCCESS) return ret;

    if (enable_sle() != ERRCODE_SUCC) {
        osal_printk("%s enable_sle fail!\r\n", SLE_LOG);
        return ERRCODE_FAIL;
    }
    osal_printk("%s SLE enabled\r\n", SLE_LOG);

    ret = register_all_cbks();
    if (ret != ERRCODE_SLE_SUCCESS) return ret;

    ret = add_fall_service();
    if (ret != ERRCODE_SLE_SUCCESS) return ret;

    osal_printk("%s init complete (adv deferred)\r\n", SLE_LOG);
    return ERRCODE_SLE_SUCCESS;
}

errcode_t sle_fall_server_start_adv(void)
{
    errcode_t ret = start_advertising();
    if (ret != ERRCODE_SLE_SUCCESS) {
        osal_printk("%s start_announce fail:%x\r\n", SLE_LOG, ret);
    } else {
        osal_printk("%s advertising started\r\n", SLE_LOG);
    }
    return ret;
}

errcode_t sle_fall_server_send_alert(const char *msg, uint16_t len)
{
    if (g_conn_hdl == 0xFFFF || g_pair_hdl == 0xFFFF) {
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
    return (g_conn_hdl != 0xFFFF) ? 1 : 0;
}
