/* Classic Bluetooth A2DP Sink + AVRCP Controller Metadata component (Core 0).
 *
 * Strictly partitioned onto Core 0 per SCHEDULING.md:
 *   - BT controller + Bluedroid tasks pinned to Core 0 (sdkconfig)
 *   - BtAppTask (dispatch queue) pinned to Core 0
 *   - BtI2STask + I2S0 DMA ISR pinned to Core 0 (bt_app_i2s.c)
 *   - Cross-core bridge to Core 1 DIS uses a short SMP-safe portMUX_TYPE
 *     spinlock guarding pure in-memory metadata snapshots only. */

#include "bt_app.h"
#include "bt_app_i2s.h"
#include "sdkconfig.h"

#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

static portMUX_TYPE s_metaMux = portMUX_INITIALIZER_UNLOCKED;
static BtApp_MetadataType s_meta;

#if defined(CONFIG_BT_AUDIO_ENABLE) && (1 == CONFIG_BT_AUDIO_ENABLE)

#include "esp_a2dp_api.h"
#include "esp_avrc_api.h"
#include "esp_bt.h"
#include "esp_bt_device.h"
#include "esp_bt_main.h"
#include "esp_err.h"
#include "esp_gap_bt_api.h"
#include "esp_log.h"
#include "nvs_flash.h"

#define BT_APP_TAG                  "BT_APP"
#define BT_APP_CORE_ID              (0)
#define BT_APP_TASK_PRIO            (10u)
#define BT_APP_TASK_STACK           (4096u)
#define BT_APP_QUEUE_LEN            (16u)
#define BT_APP_DEEPSLEEP_TIMEOUT_MS (500u)

typedef void (*BtApp_WorkCbType)(uint16_t event, void *param);
typedef void (*BtApp_CopyCbType)(void *dest, const void *src);
typedef void (*BtApp_FreeCbType)(void *param);

typedef struct
{
    uint16_t event;
    BtApp_WorkCbType cb;
    BtApp_FreeCbType freeCb;
    void *param;
} BtApp_MsgType;

enum
{
    BT_APP_EVT_STACK_UP = 0u,
    BT_APP_EVT_SHUTDOWN = 1u,
};

static QueueHandle_t s_btAppQueue = NULL;
static TaskHandle_t s_btAppTaskHdl = NULL;
static uint8_t s_avrcTl = 0u;
static esp_avrc_conn_hdl_t s_avrcConnHdl = ESP_AVRC_INVALID_CONN_HDL;
static esp_avrc_rn_evt_cap_mask_t s_avrcPeerRnCap = {0};
static uint8_t s_btStarted = 0u;
static uint8_t s_btShutdownDone = 0u;

static const char *const s_a2dConnStateStr[] = {
    "Disconnected", "Connecting", "Connected", "Disconnecting"
};
static const char *const s_a2dAudioStateStr[] = {
    "Suspended", "Started"
};

static uint8_t BtApp_AllocAvrcTl(void)
{
    if (s_avrcTl > ESP_USER_AVRC_TRANS_LABEL_MAX)
    {
        s_avrcTl = 0u;
    }
    return s_avrcTl++;
}

static bool BtApp_WorkDispatch(BtApp_WorkCbType cb, uint16_t event, const void *params,
                               size_t paramLen, BtApp_CopyCbType copyCb, BtApp_FreeCbType freeCb)
{
    if ((NULL == cb) || (NULL == s_btAppQueue))
    {
        return false;
    }

    BtApp_MsgType msg;
    memset(&msg, 0, sizeof(msg));
    msg.event = event;
    msg.cb = cb;
    msg.freeCb = freeCb;

    if ((NULL != params) && (paramLen > 0u))
    {
        msg.param = malloc(paramLen);
        if (NULL == msg.param)
        {
            ESP_LOGE(BT_APP_TAG, "malloc(%u) failed for BT event %u", (unsigned)paramLen, (unsigned)event);
            return false;
        }
        memcpy(msg.param, params, paramLen);
        if (NULL != copyCb)
        {
            copyCb(msg.param, params);
        }
    }

    if (pdTRUE != xQueueSend(s_btAppQueue, &msg, pdMS_TO_TICKS(10u)))
    {
        ESP_LOGE(BT_APP_TAG, "BtAppTask queue full (event %u)", (unsigned)event);
        if (NULL != msg.param)
        {
            if (NULL != msg.freeCb)
            {
                msg.freeCb(msg.param);
            }
            free(msg.param);
        }
        return false;
    }

    return true;
}

static void BtApp_MetaClearLocked(void)
{
    s_meta.hasMetadata = false;
    s_meta.playback = BT_APP_PLAYBACK_STOPPED;
    s_meta.title[0] = '\0';
    s_meta.artist[0] = '\0';
    s_meta.album[0] = '\0';
    s_meta.revision++;
}

static void BtApp_MetaSetConnected(bool connected)
{
    taskENTER_CRITICAL(&s_metaMux);
    s_meta.connected = connected;
    if (!connected)
    {
        BtApp_MetaClearLocked();
    }
    taskEXIT_CRITICAL(&s_metaMux);
}

static void BtApp_MetaSetPlayback(uint8_t avrcPlayback)
{
    BtApp_PlaybackStateType state = BT_APP_PLAYBACK_STOPPED;
    if (ESP_AVRC_PLAYBACK_PLAYING == avrcPlayback)
    {
        state = BT_APP_PLAYBACK_PLAYING;
    }
    else if (ESP_AVRC_PLAYBACK_PAUSED == avrcPlayback)
    {
        state = BT_APP_PLAYBACK_PAUSED;
    }

    taskENTER_CRITICAL(&s_metaMux);
    if (s_meta.playback != state)
    {
        s_meta.playback = state;
        s_meta.revision++;
    }
    taskEXIT_CRITICAL(&s_metaMux);
}

static void BtApp_MetaUpdateField(uint8_t attrId, const uint8_t *text, uint16_t textLen)
{
    char localBuf[BT_APP_META_STR_MAX];
    size_t copyLen = 0u;

    if ((NULL != text) && (textLen > 0u))
    {
        copyLen = (textLen < (BT_APP_META_STR_MAX - 1u)) ? (size_t)textLen : (BT_APP_META_STR_MAX - 1u);
        memcpy(localBuf, text, copyLen);
    }
    localBuf[copyLen] = '\0';

    taskENTER_CRITICAL(&s_metaMux);
    char *dst = NULL;
    switch (attrId)
    {
        case ESP_AVRC_MD_ATTR_TITLE:
            dst = s_meta.title;
            break;
        case ESP_AVRC_MD_ATTR_ARTIST:
            dst = s_meta.artist;
            break;
        case ESP_AVRC_MD_ATTR_ALBUM:
            dst = s_meta.album;
            break;
        default:
            break;
    }

    if (NULL != dst)
    {
        if (0 != strcmp(dst, localBuf))
        {
            memcpy(dst, localBuf, copyLen + 1u);
            s_meta.revision++;
        }
        const bool anyText = (('\0' != s_meta.title[0]) || ('\0' != s_meta.artist[0]) || ('\0' != s_meta.album[0]));
        if (s_meta.hasMetadata != anyText)
        {
            s_meta.hasMetadata = anyText;
            s_meta.revision++;
        }
    }
    taskEXIT_CRITICAL(&s_metaMux);
}

static void BtApp_AvrcCopyMetadata(void *dest, const void *src)
{
    esp_avrc_ct_cb_param_t *dstRc = (esp_avrc_ct_cb_param_t *)dest;
    const esp_avrc_ct_cb_param_t *srcRc = (const esp_avrc_ct_cb_param_t *)src;

    dstRc->meta_rsp.attr_text = NULL;
    if ((NULL != srcRc->meta_rsp.attr_text) && (srcRc->meta_rsp.attr_length > 0))
    {
        uint8_t *buf = (uint8_t *)malloc((size_t)srcRc->meta_rsp.attr_length + 1u);
        if (NULL != buf)
        {
            memcpy(buf, srcRc->meta_rsp.attr_text, (size_t)srcRc->meta_rsp.attr_length);
            buf[srcRc->meta_rsp.attr_length] = 0u;
            dstRc->meta_rsp.attr_text = buf;
        }
    }
}

static void BtApp_AvrcFreeMetadata(void *param)
{
    esp_avrc_ct_cb_param_t *rc = (esp_avrc_ct_cb_param_t *)param;
    if ((NULL != rc) && (NULL != rc->meta_rsp.attr_text))
    {
        free(rc->meta_rsp.attr_text);
        rc->meta_rsp.attr_text = NULL;
    }
}

static void BtApp_AvrcRequestMetadata(esp_avrc_conn_hdl_t connHdl)
{
    if (ESP_AVRC_INVALID_CONN_HDL == connHdl)
    {
        return;
    }
    const uint8_t attrMask = ESP_AVRC_MD_ATTR_TITLE | ESP_AVRC_MD_ATTR_ARTIST | ESP_AVRC_MD_ATTR_ALBUM;
    (void)esp_avrc_ct_send_metadata_cmd_by_handle(connHdl, BtApp_AllocAvrcTl(), attrMask);
}

static void BtApp_AvrcRegisterNotification(esp_avrc_conn_hdl_t connHdl, esp_avrc_rn_event_ids_t evtId, uint32_t param)
{
    if (ESP_AVRC_INVALID_CONN_HDL == connHdl)
    {
        return;
    }
    if (esp_avrc_rn_evt_bit_mask_operation(ESP_AVRC_BIT_MASK_OP_TEST, &s_avrcPeerRnCap, evtId))
    {
        (void)esp_avrc_ct_send_register_notification_cmd_by_handle(connHdl, BtApp_AllocAvrcTl(), evtId, param);
    }
}

static void BtApp_DevCb(esp_bt_dev_cb_event_t event, esp_bt_dev_cb_param_t *param)
{
    if (ESP_BT_DEV_NAME_RES_EVT == event)
    {
        if (ESP_BT_STATUS_SUCCESS == param->name_res.status)
        {
            ESP_LOGI(BT_APP_TAG, "Local BT device name: %s", param->name_res.name);
        }
    }
}

static void BtApp_GapCb(esp_bt_gap_cb_event_t event, esp_bt_gap_cb_param_t *param)
{
    switch (event)
    {
        case ESP_BT_GAP_AUTH_CMPL_EVT:
            if (ESP_BT_STATUS_SUCCESS == param->auth_cmpl.stat)
            {
                ESP_LOGI(BT_APP_TAG, "Pairing/auth succeeded: %s", param->auth_cmpl.device_name);
            }
            else
            {
                ESP_LOGW(BT_APP_TAG, "Pairing/auth failed, status: %d", param->auth_cmpl.stat);
            }
            break;
#if defined(CONFIG_BT_AUDIO_SSP_ENABLED) && (1 == CONFIG_BT_AUDIO_SSP_ENABLED)
        case ESP_BT_GAP_CFM_REQ_EVT:
            ESP_LOGI(BT_APP_TAG, "SSP numeric comparison: %06" PRIu32 " (auto-confirming)", param->cfm_req.num_val);
            (void)esp_bt_gap_ssp_confirm_reply(param->cfm_req.bda, true);
            break;
        case ESP_BT_GAP_KEY_NOTIF_EVT:
            ESP_LOGI(BT_APP_TAG, "SSP passkey: %06" PRIu32, param->key_notif.passkey);
            break;
#endif
        case ESP_BT_GAP_ACL_CONN_CMPL_STAT_EVT:
            ESP_LOGI(BT_APP_TAG, "ACL connected, status: 0x%x", param->acl_conn_cmpl_stat.stat);
            break;
        case ESP_BT_GAP_ACL_DISCONN_CMPL_STAT_EVT:
            ESP_LOGI(BT_APP_TAG, "ACL disconnected, reason: 0x%x", param->acl_disconn_cmpl_stat.reason);
            break;
        default:
            break;
    }
}

static void BtApp_HandleA2dEvt(uint16_t event, void *param)
{
    esp_a2d_cb_param_t *a2d = (esp_a2d_cb_param_t *)param;

    switch (event)
    {
        case ESP_A2D_PROF_STATE_EVT:
            if (ESP_A2D_INIT_SUCCESS == a2d->a2d_prof_stat.init_state)
            {
                ESP_LOGI(BT_APP_TAG, "A2DP Sink initialized");
                (void)esp_a2d_sink_get_delay_value();
            }
            break;

        case ESP_A2D_CONNECTION_STATE_EVT:
        {
            const esp_a2d_connection_state_t st = a2d->conn_stat.state;
            ESP_LOGI(BT_APP_TAG, "A2DP connection state: %s",
                     (st <= ESP_A2D_CONNECTION_STATE_DISCONNECTING) ? s_a2dConnStateStr[st] : "?");

            if (ESP_A2D_CONNECTION_STATE_CONNECTING == st)
            {
                BtAppI2s_Open();
            }
            else if (ESP_A2D_CONNECTION_STATE_CONNECTED == st)
            {
                (void)esp_bt_gap_set_scan_mode(ESP_BT_NON_CONNECTABLE, ESP_BT_NON_DISCOVERABLE);
                BtAppI2s_Start();
                BtApp_MetaSetConnected(true);
            }
            else if (ESP_A2D_CONNECTION_STATE_DISCONNECTED == st)
            {
                BtApp_MetaSetConnected(false);
                BtAppI2s_Close();
                (void)esp_bt_gap_set_scan_mode(ESP_BT_CONNECTABLE, ESP_BT_GENERAL_DISCOVERABLE);
            }
            break;
        }

        case ESP_A2D_AUDIO_STATE_EVT:
        {
            const esp_a2d_audio_state_t st = a2d->audio_stat.state;
            ESP_LOGI(BT_APP_TAG, "A2DP audio state: %s",
                     (st <= ESP_A2D_AUDIO_STATE_STARTED) ? s_a2dAudioStateStr[st] : "?");

            if (ESP_A2D_AUDIO_STATE_STARTED == st)
            {
                BtAppI2s_SetMute(false);
            }
            else
            {
                BtAppI2s_SetMute(true);
            }
            break;
        }

        case ESP_A2D_AUDIO_CFG_EVT:
            BtAppI2s_Reconfig(&a2d->audio_cfg.mcc);
            break;

        default:
            break;
    }
}

static void BtApp_A2dCb(esp_a2d_cb_event_t event, esp_a2d_cb_param_t *param)
{
    switch (event)
    {
        case ESP_A2D_PROF_STATE_EVT:
        case ESP_A2D_CONNECTION_STATE_EVT:
        case ESP_A2D_AUDIO_STATE_EVT:
        case ESP_A2D_AUDIO_CFG_EVT:
            (void)BtApp_WorkDispatch(BtApp_HandleA2dEvt, (uint16_t)event, param, sizeof(*param), NULL, NULL);
            break;
        default:
            break;
    }
}

static void BtApp_A2dDataCb(const uint8_t *data, uint32_t len)
{
    (void)BtAppI2s_WriteData(data, (size_t)len);
}

static void BtApp_HandleAvrcCtEvt(uint16_t event, void *param)
{
    esp_avrc_ct_cb_param_t *rc = (esp_avrc_ct_cb_param_t *)param;

    switch (event)
    {
        case ESP_AVRC_CT_CONNECTION_STATE_EVT:
            ESP_LOGI(BT_APP_TAG, "AVRCP CT %s", rc->conn_stat.connected ? "connected" : "disconnected");
            if (rc->conn_stat.connected)
            {
                s_avrcConnHdl = rc->conn_stat.conn_hdl;
                (void)esp_avrc_ct_send_get_rn_capabilities_cmd_by_handle(s_avrcConnHdl, BtApp_AllocAvrcTl());
            }
            else
            {
                s_avrcConnHdl = ESP_AVRC_INVALID_CONN_HDL;
                s_avrcPeerRnCap.bits = 0u;
                taskENTER_CRITICAL(&s_metaMux);
                BtApp_MetaClearLocked();
                taskEXIT_CRITICAL(&s_metaMux);
            }
            break;

        case ESP_AVRC_CT_GET_RN_CAPABILITIES_RSP_EVT:
            s_avrcPeerRnCap.bits = rc->get_rn_caps_rsp.evt_set.bits;
            ESP_LOGI(BT_APP_TAG, "AVRCP RN caps: 0x%x", s_avrcPeerRnCap.bits);
            BtApp_AvrcRegisterNotification(rc->get_rn_caps_rsp.conn_hdl, ESP_AVRC_RN_TRACK_CHANGE, 0u);
            BtApp_AvrcRegisterNotification(rc->get_rn_caps_rsp.conn_hdl, ESP_AVRC_RN_PLAY_STATUS_CHANGE, 0u);
            BtApp_AvrcRequestMetadata(rc->get_rn_caps_rsp.conn_hdl);
            (void)esp_avrc_ct_send_get_play_status_cmd_by_handle(rc->get_rn_caps_rsp.conn_hdl, BtApp_AllocAvrcTl());
            break;

        case ESP_AVRC_CT_CHANGE_NOTIFY_EVT:
            if (ESP_AVRC_RN_TRACK_CHANGE == rc->change_ntf.event_id)
            {
                BtApp_AvrcRequestMetadata(rc->change_ntf.conn_hdl);
                BtApp_AvrcRegisterNotification(rc->change_ntf.conn_hdl, ESP_AVRC_RN_TRACK_CHANGE, 0u);
            }
            else if (ESP_AVRC_RN_PLAY_STATUS_CHANGE == rc->change_ntf.event_id)
            {
                BtApp_MetaSetPlayback(rc->change_ntf.event_parameter.playback);
                BtApp_AvrcRegisterNotification(rc->change_ntf.conn_hdl, ESP_AVRC_RN_PLAY_STATUS_CHANGE, 0u);
            }
            break;

        case ESP_AVRC_CT_PLAY_STATUS_RSP_EVT:
            BtApp_MetaSetPlayback(rc->play_status_rsp.play_status);
            break;

        case ESP_AVRC_CT_METADATA_RSP_EVT:
            ESP_LOGI(BT_APP_TAG, "AVRCP metadata attr 0x%x: %s",
                     rc->meta_rsp.attr_id,
                     (NULL != rc->meta_rsp.attr_text) ? (const char *)rc->meta_rsp.attr_text : "");
            BtApp_MetaUpdateField(rc->meta_rsp.attr_id, rc->meta_rsp.attr_text, rc->meta_rsp.attr_length);
            break;

        default:
            break;
    }
}

static void BtApp_AvrcCtCb(esp_avrc_ct_cb_event_t event, esp_avrc_ct_cb_param_t *param)
{
    switch (event)
    {
        case ESP_AVRC_CT_METADATA_RSP_EVT:
            (void)BtApp_WorkDispatch(BtApp_HandleAvrcCtEvt, (uint16_t)event, param, sizeof(*param),
                                     BtApp_AvrcCopyMetadata, BtApp_AvrcFreeMetadata);
            break;
        case ESP_AVRC_CT_CONNECTION_STATE_EVT:
        case ESP_AVRC_CT_GET_RN_CAPABILITIES_RSP_EVT:
        case ESP_AVRC_CT_CHANGE_NOTIFY_EVT:
        case ESP_AVRC_CT_PLAY_STATUS_RSP_EVT:
            (void)BtApp_WorkDispatch(BtApp_HandleAvrcCtEvt, (uint16_t)event, param, sizeof(*param), NULL, NULL);
            break;
        default:
            break;
    }
}

static void BtApp_HandleAvrcTgEvt(uint16_t event, void *param)
{
    esp_avrc_tg_cb_param_t *rc = (esp_avrc_tg_cb_param_t *)param;

    switch (event)
    {
        case ESP_AVRC_TG_CONNECTION_STATE_EVT:
            ESP_LOGI(BT_APP_TAG, "AVRCP TG %s", rc->conn_stat.connected ? "connected" : "disconnected");
            break;
        default:
            break;
    }
}

static void BtApp_AvrcTgCb(esp_avrc_tg_cb_event_t event, esp_avrc_tg_cb_param_t *param)
{
    switch (event)
    {
        case ESP_AVRC_TG_CONNECTION_STATE_EVT:
        case ESP_AVRC_TG_PROF_STATE_EVT:
            (void)BtApp_WorkDispatch(BtApp_HandleAvrcTgEvt, (uint16_t)event, param, sizeof(*param), NULL, NULL);
            break;
        default:
            break;
    }
}

static void BtApp_HandleStackEvt(uint16_t event, void *param)
{
    (void)param;

    if (BT_APP_EVT_STACK_UP == event)
    {
        (void)esp_bt_gap_set_device_name(CONFIG_BT_AUDIO_DEVICE_NAME);
        (void)esp_bt_dev_register_callback(BtApp_DevCb);
        (void)esp_bt_gap_register_callback(BtApp_GapCb);

        /* AVRCP must be initialized before A2DP in ESP-IDF v6.x so AVCTP (PSM 23) is accepted. */
        (void)esp_avrc_ct_register_callback(BtApp_AvrcCtCb);
        ESP_ERROR_CHECK(esp_avrc_ct_init());

        (void)esp_avrc_tg_register_callback(BtApp_AvrcTgCb);
        esp_avrc_tg_cfg_t tgCfg = ESP_AVRC_TG_CFG_DEFAULT();
        ESP_ERROR_CHECK(esp_avrc_tg_init_with_cfg(&tgCfg));

        (void)esp_a2d_register_callback(BtApp_A2dCb);
        ESP_ERROR_CHECK(esp_a2d_sink_init());
        (void)esp_a2d_sink_register_data_callback(BtApp_A2dDataCb);

        (void)esp_bt_gap_get_device_name();
        (void)esp_bt_gap_set_scan_mode(ESP_BT_CONNECTABLE, ESP_BT_GENERAL_DISCOVERABLE);
    }
    else if (BT_APP_EVT_SHUTDOWN == event)
    {
        BtApp_MetaSetConnected(false);
        BtAppI2s_Close();
        (void)esp_bt_gap_set_scan_mode(ESP_BT_NON_CONNECTABLE, ESP_BT_NON_DISCOVERABLE);
        (void)esp_bluedroid_disable();
        (void)esp_bluedroid_deinit();
        (void)esp_bt_controller_disable();
        (void)esp_bt_controller_deinit();
        __atomic_store_n(&s_btShutdownDone, 1u, __ATOMIC_RELEASE);
    }
}

static void BtApp_TaskHandler(void *arg)
{
    (void)arg;
    BtApp_MsgType msg;

    for (;;)
    {
        if (pdTRUE == xQueueReceive(s_btAppQueue, &msg, portMAX_DELAY))
        {
            if (NULL != msg.cb)
            {
                msg.cb(msg.event, msg.param);
            }
            if (NULL != msg.param)
            {
                if (NULL != msg.freeCb)
                {
                    msg.freeCb(msg.param);
                }
                free(msg.param);
            }
            if (0u != __atomic_load_n(&s_btShutdownDone, __ATOMIC_ACQUIRE))
            {
                vTaskSuspend(NULL);
            }
        }
    }
}

void BtApp_Init(void)
{
    /* Classic BT stack and I2S audio belong strictly on Core 0 (per SCHEDULING.md). */
    configASSERT(BT_APP_CORE_ID == xPortGetCoreID());

    BtAppI2s_InitPins();

    esp_err_t err = nvs_flash_init();
    if ((ESP_ERR_NVS_NO_FREE_PAGES == err) || (ESP_ERR_NVS_NEW_VERSION_FOUND == err))
    {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);

    /* Release BLE controller DRAM since ESP32 audio uses Classic BT BR/EDR only. */
    ESP_ERROR_CHECK(esp_bt_controller_mem_release(ESP_BT_MODE_BLE));

    esp_bt_controller_config_t btCfg = BT_CONTROLLER_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_bt_controller_init(&btCfg));
    ESP_ERROR_CHECK(esp_bt_controller_enable(ESP_BT_MODE_CLASSIC_BT));

    esp_bluedroid_config_t bluedroidCfg = BT_BLUEDROID_INIT_CONFIG_DEFAULT();
#if !defined(CONFIG_BT_AUDIO_SSP_ENABLED) || (0 == CONFIG_BT_AUDIO_SSP_ENABLED)
    bluedroidCfg.ssp_en = false;
#endif
    ESP_ERROR_CHECK(esp_bluedroid_init_with_cfg(&bluedroidCfg));
    ESP_ERROR_CHECK(esp_bluedroid_enable());

#if defined(CONFIG_BT_AUDIO_SSP_ENABLED) && (1 == CONFIG_BT_AUDIO_SSP_ENABLED)
    esp_bt_io_cap_t ioCap = ESP_BT_IO_CAP_IO;
    (void)esp_bt_gap_set_security_param(ESP_BT_SP_IOCAP_MODE, &ioCap, sizeof(uint8_t));
#endif

    esp_bt_pin_code_t pinCode = {'1', '2', '3', '4'};
    (void)esp_bt_gap_set_pin(ESP_BT_PIN_TYPE_FIXED, 4u, pinCode);

    s_btAppQueue = xQueueCreate(BT_APP_QUEUE_LEN, sizeof(BtApp_MsgType));
    configASSERT(NULL != s_btAppQueue);

    BaseType_t ok = xTaskCreatePinnedToCore(
        BtApp_TaskHandler, "BtAppTask", BT_APP_TASK_STACK, NULL,
        BT_APP_TASK_PRIO, &s_btAppTaskHdl, BT_APP_CORE_ID);
    configASSERT(pdPASS == ok);

    __atomic_store_n(&s_btShutdownDone, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&s_btStarted, 1u, __ATOMIC_RELEASE);

    (void)BtApp_WorkDispatch(BtApp_HandleStackEvt, BT_APP_EVT_STACK_UP, NULL, 0u, NULL, NULL);
    ESP_LOGI(BT_APP_TAG, "Classic BT A2DP Sink/AVRCP started on Core %d", xPortGetCoreID());
}

void BtApp_PrepareDeepSleep(void)
{
    BtAppI2s_SetMute(true);

    if (0u == __atomic_load_n(&s_btStarted, __ATOMIC_ACQUIRE))
    {
        return;
    }

    (void)BtApp_WorkDispatch(BtApp_HandleStackEvt, BT_APP_EVT_SHUTDOWN, NULL, 0u, NULL, NULL);
    for (uint32_t elapsed = 0u; elapsed < BT_APP_DEEPSLEEP_TIMEOUT_MS; elapsed += 10u)
    {
        if (0u != __atomic_load_n(&s_btShutdownDone, __ATOMIC_ACQUIRE))
        {
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(10u));
    }
}

#else /* !CONFIG_BT_AUDIO_ENABLE */

void BtApp_Init(void)
{
}

void BtApp_PrepareDeepSleep(void)
{
}

#endif /* CONFIG_BT_AUDIO_ENABLE */

bool BtApp_IsMetadataAvailable(void)
{
    bool available;
    taskENTER_CRITICAL(&s_metaMux);
    available = (s_meta.connected && s_meta.hasMetadata);
    taskEXIT_CRITICAL(&s_metaMux);
    return available;
}

bool BtApp_GetMetadata(BtApp_MetadataType *out)
{
    if (NULL == out)
    {
        return false;
    }

    taskENTER_CRITICAL(&s_metaMux);
    *out = s_meta;
    taskEXIT_CRITICAL(&s_metaMux);
    return (out->connected && out->hasMetadata);
}
