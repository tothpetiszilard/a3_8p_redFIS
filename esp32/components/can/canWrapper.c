#include "canWrapper.h"
#include "canWrapper_Cfg.h"
#include <string.h>
#include "driver/gpio.h"
#include "esp_attr.h"
#include "esp_err.h"
#include "esp_twai.h"
#include "esp_twai_onchip.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#define CAN_TX_GPIO          (GPIO_NUM_21)
#define CAN_RX_GPIO          (GPIO_NUM_32)
#define CAN_BITRATE          (500000u)
#define CAN_TX_QUEUE_DEPTH   (16u) /* Fits a full 15-frame TP2.0 block + 1 control/ACK frame */
#define CAN_TX_POOL_SIZE     (CAN_TX_QUEUE_DEPTH)
#define CAN_RX_RING_SIZE     (32u) /* Power of two for lock-free SPSC masking */
#define CAN_RX_RING_MASK     (CAN_RX_RING_SIZE - 1u)
#define CAN_SW_FILTER_SLOTS  (4u)
#define CAN_TX_TIMEOUT_MS    (5)
#define CAN_INTR_PRIORITY    (2)   /* Deterministic medium-high IRQ priority on Core 1 */

typedef struct {
    uint32_t id;
    uint8_t dlc;
    uint8_t data[TWAI_FRAME_MAX_LEN];
} Can_RxMsgType;

typedef struct {
    twai_frame_t frame;
    uint8_t data[TWAI_FRAME_MAX_LEN];
} Can_TxSlotType;

static twai_node_handle_t nodeHdl = NULL;
static TaskHandle_t DRAM_ATTR canTaskHdl = NULL;

/* Lock-free SPSC RX ring buffer (producer: Core 1 TWAI ISR, consumer: Core 1 CanTp task) */
static Can_RxMsgType DRAM_ATTR canRxRing[CAN_RX_RING_SIZE];
static uint32_t DRAM_ATTR canRxHead = 0u;
static uint32_t DRAM_ATTR canRxTail = 0u;
static uint32_t DRAM_ATTR canRxDropped = 0u;
static uint8_t DRAM_ATTR canBusOffPending = 0u;
static uint16_t DRAM_ATTR canSwFilterIds[CAN_SW_FILTER_SLOTS] = {0u};

/* Static TX slot pool queue in DRAM */
static StaticQueue_t DRAM_ATTR canTxFreeQueueStruct;
static uint8_t DRAM_ATTR canTxFreeQueueStorage[CAN_TX_POOL_SIZE * sizeof(Can_TxSlotType *)];
static QueueHandle_t DRAM_ATTR canTxFreeQueue = NULL;
static Can_TxSlotType DRAM_ATTR canTxPool[CAN_TX_POOL_SIZE];

static bool Can_RxDoneCb(twai_node_handle_t handle, const twai_rx_done_event_data_t *edata, void *user_ctx);
static bool Can_TxDoneCb(twai_node_handle_t handle, const twai_tx_done_event_data_t *edata, void *user_ctx);
static bool Can_StateChangeCb(twai_node_handle_t handle, const twai_state_change_event_data_t *edata, void *user_ctx);

static inline bool IRAM_ATTR Can_IsRxIdWanted(uint32_t id)
{
    if ((CAN_STALK_RXID == id) || (CAN_IGNITION_RXID == id))
    {
        return true;
    }
    for (uint32_t i = 0u; i < CAN_SW_FILTER_SLOTS; i++)
    {
        const uint16_t allowed = __atomic_load_n(&canSwFilterIds[i], __ATOMIC_RELAXED);
        if ((0u != allowed) && ((uint32_t)allowed == id))
        {
            return true;
        }
    }
    return false;
}

static void Can_ResetTxPool(void)
{
    xQueueReset(canTxFreeQueue);
    for (uint32_t i = 0u; i < CAN_TX_POOL_SIZE; i++)
    {
        Can_TxSlotType *slot = &canTxPool[i];
        (void)xQueueSend(canTxFreeQueue, &slot, 0);
    }
}

void Can_SetDynamicRxId(uint8_t slot, uint16_t canId)
{
    if (slot < CAN_SW_FILTER_SLOTS)
    {
        __atomic_store_n(&canSwFilterIds[slot], canId, __ATOMIC_RELEASE);
    }
}

void Can_NotifyTxPending(void)
{
    TaskHandle_t taskHdl = __atomic_load_n(&canTaskHdl, __ATOMIC_ACQUIRE);
    if (NULL != taskHdl)
    {
        (void)xTaskNotify(taskHdl, CAN_EVT_TX_REQ, eSetBits);
    }
}

void Can_Init(void)
{
    /* Must run on Core 1 so esp_intr_alloc binds the TWAI ISR to Core 1, keeping Core 0 free for BT/Wi-Fi */
    configASSERT(1 == xPortGetCoreID());

    twai_onchip_node_config_t nodeCfg =
    {
        .io_cfg = {
            .tx = CAN_TX_GPIO,
            .rx = CAN_RX_GPIO,
            .quanta_clk_out = GPIO_NUM_NC,
            .bus_off_indicator = GPIO_NUM_NC,
        },
        .clk_src = 0,
        .bit_timing = {
            .bitrate = CAN_BITRATE, /* 500kbps for cluster CAN */
            .sp_permill = 0u,       /* Default 80.0% sample point for 500kbps */
            .ssp_permill = 0u,      /* Disable triple sampling on classic TWAI */
        },
        .fail_retry_cnt = -1, /* Hardware retry limit: -1 for re-trans forever */
        .tx_queue_depth = CAN_TX_QUEUE_DEPTH,
        .intr_priority = CAN_INTR_PRIORITY,
        .flags = {
            .enable_self_test = false,
            .enable_loopback = false,
            .enable_listen_only = false,
            .no_receive_rtr = true, /* Don't receive remote frames */
        }
    };

    __atomic_store_n(&canRxHead, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&canRxTail, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&canRxDropped, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&canBusOffPending, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&canTaskHdl, xTaskGetCurrentTaskHandle(), __ATOMIC_RELEASE);

    canTxFreeQueue = xQueueCreateStatic(
        CAN_TX_POOL_SIZE,
        sizeof(Can_TxSlotType *),
        canTxFreeQueueStorage,
        &canTxFreeQueueStruct);
    configASSERT(NULL != canTxFreeQueue);
    Can_ResetTxPool();

    ESP_ERROR_CHECK(twai_new_node_onchip(&nodeCfg, &nodeHdl));
    twai_event_callbacks_t user_cbs =
    {
        .on_rx_done = Can_RxDoneCb,
        .on_tx_done = Can_TxDoneCb,
        .on_state_change = Can_StateChangeCb,
    };
    ESP_ERROR_CHECK(twai_node_register_event_callbacks(nodeHdl, &user_cbs, NULL));

    // Set up CAN ID dual mask filter (esp_driver_twai mask: 1 = must match, 0 = don't care)
    // ---- Filter 1:
    // 01101011111 0x35F (stalk buttons)
    // 10101110101 0x575 (ignition)
    // ID:   00101010101 0x155
    // Mask: 00111010101 0x1D5
    // ---- Filter 2:
    // 01000000001 0x201 (engine diag)
    // 01000000111 0x207 (dash diag)
    // 01100000000 0x300 (all diag)
    // 11011000001 0x6C1 (dash)
    // 11011000010 0x6C2 (navi, gw mode)
    // 11011000011 0x6C3 (dash, alternative mode)
    // ID:   01000000000 0x200
    // Mask: 01000111000 0x238
    twai_mask_filter_config_t dual_config = twai_make_dual_filter(0x155u, 0x1D5u, 0x200u, 0x238u, false);
    ESP_ERROR_CHECK(twai_node_config_mask_filter(nodeHdl, 0, &dual_config));
    ESP_ERROR_CHECK(twai_node_enable(nodeHdl));

    #if (1 == CONFIG_BENCH_TEST_MODE)
    CAN_IGN_RXINDICATION(7u); // Ignition is always active on the test-bench
    #else
    CAN_IGN_RXINDICATION(0u); // Go to sleep if no message received for ~30 seconds
    #endif
}

static bool IRAM_ATTR Can_TxDoneCb(twai_node_handle_t handle, const twai_tx_done_event_data_t *edata, void *user_ctx)
{
    (void)handle;
    (void)user_ctx;
    BaseType_t highTaskWoken = pdFALSE;
    if ((NULL != edata) && (NULL != edata->done_tx_frame) && (NULL != canTxFreeQueue))
    {
        Can_TxSlotType *slot = (Can_TxSlotType *)edata->done_tx_frame;
        (void)xQueueSendFromISR(canTxFreeQueue, &slot, &highTaskWoken);
    }
    return (pdTRUE == highTaskWoken);
}

static bool IRAM_ATTR Can_StateChangeCb(twai_node_handle_t handle, const twai_state_change_event_data_t *edata, void *user_ctx)
{
    (void)handle;
    (void)user_ctx;
    BaseType_t highTaskWoken = pdFALSE;
    if ((NULL != edata) && (TWAI_ERROR_BUS_OFF == edata->new_sta))
    {
        __atomic_store_n(&canBusOffPending, 1u, __ATOMIC_RELEASE);
        TaskHandle_t taskHdl = __atomic_load_n(&canTaskHdl, __ATOMIC_RELAXED);
        if (NULL != taskHdl)
        {
            (void)xTaskNotifyFromISR(taskHdl, CAN_EVT_BUS_OFF, eSetBits, &highTaskWoken);
        }
    }
    return (pdTRUE == highTaskWoken);
}

static bool IRAM_ATTR Can_RxDoneCb(twai_node_handle_t handle, const twai_rx_done_event_data_t *edata, void *user_ctx)
{
    (void)edata;
    (void)user_ctx;
    BaseType_t highTaskWoken = pdFALSE;
    Can_RxMsgType msg = {0};
    twai_frame_t rx_frame =
    {
        .buffer = msg.data,
        .buffer_len = sizeof(msg.data),
    };

    if ((ESP_OK == twai_node_receive_from_isr(handle, &rx_frame)) && (rx_frame.header.dlc > 0u))
    {
        if (!rx_frame.header.ide && !rx_frame.header.rtr && Can_IsRxIdWanted(rx_frame.header.id))
        {
            const uint32_t head = canRxHead;
            const uint32_t tail = __atomic_load_n(&canRxTail, __ATOMIC_ACQUIRE);
            if ((head - tail) < CAN_RX_RING_SIZE)
            {
                msg.id = rx_frame.header.id;
                msg.dlc = (rx_frame.header.dlc <= TWAI_FRAME_MAX_LEN) ? (uint8_t)rx_frame.header.dlc : TWAI_FRAME_MAX_LEN;
                canRxRing[head & CAN_RX_RING_MASK] = msg;
                __atomic_store_n(&canRxHead, head + 1u, __ATOMIC_RELEASE);

                TaskHandle_t taskHdl = __atomic_load_n(&canTaskHdl, __ATOMIC_RELAXED);
                if (NULL != taskHdl)
                {
                    (void)xTaskNotifyFromISR(taskHdl, CAN_EVT_RX, eSetBits, &highTaskWoken);
                }
            }
            else
            {
                canRxDropped++;
            }
        }
    }
    return (pdTRUE == highTaskWoken);
}

static void Can_TryBusOffRecovery(void)
{
    twai_node_status_t status = {0};
    if ((NULL != nodeHdl) && (ESP_OK == twai_node_get_info(nodeHdl, &status, NULL)) && (TWAI_ERROR_BUS_OFF == status.state))
    {
        (void)twai_node_recover(nodeHdl);
    }
}

static bool Can_PopRx(Can_RxMsgType *outMsg)
{
    const uint32_t tail = canRxTail;
    const uint32_t head = __atomic_load_n(&canRxHead, __ATOMIC_ACQUIRE);
    if (tail == head)
    {
        return false;
    }
    *outMsg = canRxRing[tail & CAN_RX_RING_MASK];
    __atomic_store_n(&canRxTail, tail + 1u, __ATOMIC_RELEASE);
    return true;
}

void Can_ProcessEvents(void)
{
    Can_RxMsgType msg;

    if (0u != __atomic_exchange_n(&canBusOffPending, 0u, __ATOMIC_ACQ_REL))
    {
        Can_TryBusOffRecovery();
    }

    while (Can_PopRx(&msg))
    {
        if (CAN_STALK_RXID == msg.id)
        {
            CAN_STALK_RXINDICATION(msg.data[1u]);
        }
        else if (CAN_IGNITION_RXID == msg.id)
        {
            CAN_IGN_RXINDICATION(msg.data[0u]);
        }
        else
        {
            CANTP_RXINDICATION((uint16_t)msg.id, msg.dlc, msg.data);
        }
    }
}

void Can_Receive(void *pvParameters)
{
    (void)pvParameters;
    Can_ProcessEvents();
}

Can_ReturnType Can_Write(uint16_t id, uint8_t len, uint8_t * dataPtr)
{
    Can_ReturnType retVal = CAN_ERR;
    Can_TxSlotType *slot = NULL;
    esp_err_t result;
    const bool schedulerRunning = (taskSCHEDULER_RUNNING == xTaskGetSchedulerState());
    TickType_t waitTicks = schedulerRunning ? pdMS_TO_TICKS(CAN_TX_TIMEOUT_MS) : 0u;
    const int txTimeoutMs = schedulerRunning ? CAN_TX_TIMEOUT_MS : 0;

    if ((NULL == nodeHdl) || (NULL == canTxFreeQueue) || (len > TWAI_FRAME_MAX_LEN) || ((len > 0u) && (NULL == dataPtr)))
    {
        return CAN_ERR;
    }

    if (schedulerRunning && (0u == waitTicks))
    {
        waitTicks = 1u;
    }

    if (pdTRUE != xQueueReceive(canTxFreeQueue, &slot, waitTicks))
    {
        esp_err_t idleResult = twai_node_transmit_wait_all_done(nodeHdl, 0);
        if (ESP_OK == idleResult)
        {
            // Reclaim slots if a prior bus-off dropped an in-flight frame and the driver is now idle
            Can_ResetTxPool();
            if (pdTRUE != xQueueReceive(canTxFreeQueue, &slot, 0))
            {
                return CAN_ERR;
            }
        }
        else
        {
            if (ESP_ERR_INVALID_STATE == idleResult)
            {
                Can_TryBusOffRecovery();
            }
            return CAN_ERR;
        }
    }

    memset(&slot->frame, 0, sizeof(slot->frame));
    if (len > 0u)
    {
        memcpy(slot->data, dataPtr, len);
    }
    slot->frame.header.id = id;
    slot->frame.header.ide = false;
    slot->frame.header.rtr = false;
    slot->frame.header.fdf = false;
    slot->frame.header.dlc = len;
    slot->frame.buffer = slot->data;
    slot->frame.buffer_len = len;

    result = twai_node_transmit(nodeHdl, &slot->frame, txTimeoutMs);
    if (ESP_OK == result)
    {
        retVal = CAN_OK;
    }
    else
    {
        (void)xQueueSend(canTxFreeQueue, &slot, 0);
        if (ESP_ERR_INVALID_STATE == result)
        {
            Can_TryBusOffRecovery();
        }
    }
    return retVal;
}

void Can_DeInit(void)
{
    __atomic_store_n(&canTaskHdl, NULL, __ATOMIC_RELEASE);
    if (NULL != nodeHdl)
    {
        (void)twai_node_disable(nodeHdl);
        (void)twai_node_delete(nodeHdl);
        nodeHdl = NULL;
    }
    if (NULL != canTxFreeQueue)
    {
        vQueueDelete(canTxFreeQueue);
        canTxFreeQueue = NULL;
    }
}
