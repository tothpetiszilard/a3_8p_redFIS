/* PCM5102A I2S DAC driver and audio output task pinned strictly to Core 0.
 *
 * Wiring:
 *   IO22 -> PCM5102A SCK  (driven LOW: ESP32 only supports MCLK on GPIO 0/1/3;
 *                          PCM5102A generates SCK internally from BCK via PLL)
 *   IO25 -> PCM5102A DIN  (I2S DOUT)
 *   IO26 -> PCM5102A LRCK (I2S WS)
 *   IO27 -> PCM5102A BCK  (I2S BCLK)
 *   IO13 -> PCM5102A XSMT (active-low soft-mute: LOW = muted, HIGH = unmuted)
 *   FLT, DEMP, FMT wired to GND (normal filter, de-emphasis off, Philips I2S). */

#include "bt_app_i2s.h"

#if defined(CONFIG_BT_AUDIO_ENABLE) && (1 == CONFIG_BT_AUDIO_ENABLE)

#include <string.h>
#include "driver/gpio.h"
#include "driver/i2s_std.h"
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/ringbuf.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#define BT_I2S_TAG                  "BT_I2S"
#define BT_I2S_CORE_ID              (0)
#define BT_I2S_TASK_PRIO            (configMAX_PRIORITIES - 3)
#define BT_I2S_TASK_STACK           (3072u)
#define BT_I2S_RINGBUF_SIZE         (32u * 1024u)
#define BT_I2S_RINGBUF_PREFETCH     (20u * 1024u)
#define BT_I2S_DMA_CHUNK_BYTES      (240u * 6u)
#define BT_I2S_DEFAULT_SAMPLE_RATE  (44100u)
#define BT_I2S_SOFT_MUTE_WAIT_MS    (5u)

typedef enum
{
    BT_I2S_RB_PREFETCHING = 0,
    BT_I2S_RB_PROCESSING,
    BT_I2S_RB_DROPPING,
} BtI2s_RbModeType;

typedef enum
{
    BT_I2S_CHAN_IDLE = 0,
    BT_I2S_CHAN_OPENED,
    BT_I2S_CHAN_ENABLED,
} BtI2s_ChanStateType;

typedef struct
{
    i2s_chan_handle_t txChan;
    BtI2s_ChanStateType chanState;
    TaskHandle_t taskHdl;
    RingbufHandle_t ringbuf;
    SemaphoreHandle_t writeSem;
    BtI2s_RbModeType rbMode;
    bool acceptData;
    uint32_t activeWriters;
    uint8_t stopRequested;
    uint8_t taskRunning;
} BtI2s_CtrlType;

static portMUX_TYPE s_i2sMux = portMUX_INITIALIZER_UNLOCKED;
static BtI2s_CtrlType s_i2s;

static void BtAppI2s_TaskHandler(void *arg)
{
    (void)arg;
    size_t itemSize = 0u;
    size_t bytesWritten = 0u;

    __atomic_store_n(&s_i2s.taskRunning, 1u, __ATOMIC_RELEASE);

    while (0u == __atomic_load_n(&s_i2s.stopRequested, __ATOMIC_ACQUIRE))
    {
        if (pdTRUE == xSemaphoreTake(s_i2s.writeSem, portMAX_DELAY))
        {
            while (0u == __atomic_load_n(&s_i2s.stopRequested, __ATOMIC_ACQUIRE))
            {
                itemSize = 0u;
                uint8_t *data = (uint8_t *)xRingbufferReceiveUpTo(
                    s_i2s.ringbuf, &itemSize, pdMS_TO_TICKS(20u), BT_I2S_DMA_CHUNK_BYTES);
                if (0u == itemSize)
                {
                    if (0u == __atomic_load_n(&s_i2s.stopRequested, __ATOMIC_ACQUIRE))
                    {
                        ESP_LOGD(BT_I2S_TAG, "Ringbuffer underflow -> prefetching");
                        taskENTER_CRITICAL(&s_i2sMux);
                        s_i2s.rbMode = BT_I2S_RB_PREFETCHING;
                        taskEXIT_CRITICAL(&s_i2sMux);
                    }
                    break;
                }

                if (BT_I2S_CHAN_ENABLED == s_i2s.chanState)
                {
                    (void)i2s_channel_write(s_i2s.txChan, data, itemSize, &bytesWritten, pdMS_TO_TICKS(100u));
                }
                vRingbufferReturnItem(s_i2s.ringbuf, (void *)data);
            }
        }
    }

    s_i2s.taskHdl = NULL;
    __atomic_store_n(&s_i2s.taskRunning, 0u, __ATOMIC_RELEASE);
    vTaskDelete(NULL);
}

static i2s_std_slot_config_t BtAppI2s_MakeSlotCfg(int chCount)
{
    i2s_slot_mode_t slotMode = (1 == chCount) ? I2S_SLOT_MODE_MONO : I2S_SLOT_MODE_STEREO;
    i2s_std_slot_config_t slotCfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, slotMode);
    return slotCfg;
}

void BtAppI2s_InitPins(void)
{
#if (CONFIG_BT_AUDIO_DAC_MUTE_PIN >= 0)
    gpio_reset_pin((gpio_num_t)CONFIG_BT_AUDIO_DAC_MUTE_PIN);
    gpio_set_direction((gpio_num_t)CONFIG_BT_AUDIO_DAC_MUTE_PIN, GPIO_MODE_OUTPUT);
    gpio_set_level((gpio_num_t)CONFIG_BT_AUDIO_DAC_MUTE_PIN, 0);
#endif

#if (CONFIG_BT_AUDIO_I2S_SCK_PIN >= 0)
    gpio_reset_pin((gpio_num_t)CONFIG_BT_AUDIO_I2S_SCK_PIN);
    gpio_set_direction((gpio_num_t)CONFIG_BT_AUDIO_I2S_SCK_PIN, GPIO_MODE_OUTPUT);
    gpio_set_level((gpio_num_t)CONFIG_BT_AUDIO_I2S_SCK_PIN, 0);
#endif
}

void BtAppI2s_SetMute(bool mute)
{
#if (CONFIG_BT_AUDIO_DAC_MUTE_PIN >= 0)
    gpio_set_level((gpio_num_t)CONFIG_BT_AUDIO_DAC_MUTE_PIN, mute ? 0 : 1);
#else
    (void)mute;
#endif
}

void BtAppI2s_Open(void)
{
    /* Bind I2S DMA interrupt strictly to Core 0 (per SCHEDULING.md). */
    configASSERT(BT_I2S_CORE_ID == xPortGetCoreID());

    if (BT_I2S_CHAN_IDLE != s_i2s.chanState)
    {
        return;
    }

    i2s_chan_config_t chanCfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    chanCfg.auto_clear = true;

    i2s_std_config_t stdCfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(BT_I2S_DEFAULT_SAMPLE_RATE),
        .slot_cfg = BtAppI2s_MakeSlotCfg(2),
        .gpio_cfg = {
            .mclk = I2S_GPIO_UNUSED,
            .bclk = (gpio_num_t)CONFIG_BT_AUDIO_I2S_BCK_PIN,
            .ws = (gpio_num_t)CONFIG_BT_AUDIO_I2S_LRCK_PIN,
            .dout = (gpio_num_t)CONFIG_BT_AUDIO_I2S_DOUT_PIN,
            .din = I2S_GPIO_UNUSED,
            .invert_flags = {
                .mclk_inv = false,
                .bclk_inv = false,
                .ws_inv = false,
            },
        },
    };

    ESP_ERROR_CHECK(i2s_new_channel(&chanCfg, &s_i2s.txChan, NULL));
    ESP_ERROR_CHECK(i2s_channel_init_std_mode(s_i2s.txChan, &stdCfg));
    s_i2s.chanState = BT_I2S_CHAN_OPENED;
    ESP_LOGI(BT_I2S_TAG, "I2S0 opened on Core %d (BCK=%d, LRCK=%d, DOUT=%d, SCK=%d LOW, XSMT=%d)",
             xPortGetCoreID(), CONFIG_BT_AUDIO_I2S_BCK_PIN, CONFIG_BT_AUDIO_I2S_LRCK_PIN,
             CONFIG_BT_AUDIO_I2S_DOUT_PIN, CONFIG_BT_AUDIO_I2S_SCK_PIN, CONFIG_BT_AUDIO_DAC_MUTE_PIN);
}

void BtAppI2s_Start(void)
{
    configASSERT(BT_I2S_CORE_ID == xPortGetCoreID());

    if (BT_I2S_CHAN_ENABLED == s_i2s.chanState)
    {
        return;
    }
    if (BT_I2S_CHAN_IDLE == s_i2s.chanState)
    {
        BtAppI2s_Open();
    }
    if (BT_I2S_CHAN_OPENED != s_i2s.chanState)
    {
        ESP_LOGE(BT_I2S_TAG, "Cannot start I2S in state %d", (int)s_i2s.chanState);
        return;
    }

    if (NULL == s_i2s.writeSem)
    {
        s_i2s.writeSem = xSemaphoreCreateBinary();
        if (NULL == s_i2s.writeSem)
        {
            ESP_LOGE(BT_I2S_TAG, "Failed to create I2S write semaphore");
            return;
        }
    }

    if (NULL == s_i2s.ringbuf)
    {
        s_i2s.ringbuf = xRingbufferCreate(BT_I2S_RINGBUF_SIZE, RINGBUF_TYPE_BYTEBUF);
        if (NULL == s_i2s.ringbuf)
        {
            ESP_LOGE(BT_I2S_TAG, "Failed to create I2S ringbuffer (%u B)", (unsigned)BT_I2S_RINGBUF_SIZE);
            vSemaphoreDelete(s_i2s.writeSem);
            s_i2s.writeSem = NULL;
            return;
        }
    }

    ESP_ERROR_CHECK(i2s_channel_enable(s_i2s.txChan));
    s_i2s.chanState = BT_I2S_CHAN_ENABLED;

    __atomic_store_n(&s_i2s.stopRequested, 0u, __ATOMIC_RELEASE);

    taskENTER_CRITICAL(&s_i2sMux);
    s_i2s.rbMode = BT_I2S_RB_PREFETCHING;
    s_i2s.acceptData = true;
    taskEXIT_CRITICAL(&s_i2sMux);

    if (NULL == s_i2s.taskHdl)
    {
        BaseType_t ok = xTaskCreatePinnedToCore(
            BtAppI2s_TaskHandler, "BtI2STask", BT_I2S_TASK_STACK, NULL,
            BT_I2S_TASK_PRIO, &s_i2s.taskHdl, BT_I2S_CORE_ID);
        if (pdPASS != ok)
        {
            ESP_LOGE(BT_I2S_TAG, "Failed to create BtI2STask on Core %d", BT_I2S_CORE_ID);
            taskENTER_CRITICAL(&s_i2sMux);
            s_i2s.acceptData = false;
            taskEXIT_CRITICAL(&s_i2sMux);
            (void)i2s_channel_disable(s_i2s.txChan);
            s_i2s.chanState = BT_I2S_CHAN_OPENED;
        }
    }
}

void BtAppI2s_Stop(void)
{
    BtAppI2s_SetMute(true);
    if (BT_I2S_CHAN_ENABLED == s_i2s.chanState)
    {
        /* Let PCM5102A soft-mute ramp down while BCK/LRCK are still clocking. */
        vTaskDelay(pdMS_TO_TICKS(BT_I2S_SOFT_MUTE_WAIT_MS));
        ESP_ERROR_CHECK(i2s_channel_disable(s_i2s.txChan));
        s_i2s.chanState = BT_I2S_CHAN_OPENED;
    }
}

void BtAppI2s_Close(void)
{
    BtAppI2s_SetMute(true);

    /* Reject new A2DP data packets and wait for any in-flight writer to finish. */
    taskENTER_CRITICAL(&s_i2sMux);
    s_i2s.acceptData = false;
    taskEXIT_CRITICAL(&s_i2sMux);

    for (uint32_t waitMs = 0u; waitMs < 100u; waitMs++)
    {
        taskENTER_CRITICAL(&s_i2sMux);
        uint32_t writers = s_i2s.activeWriters;
        taskEXIT_CRITICAL(&s_i2sMux);
        if (0u == writers)
        {
            break;
        }
        vTaskDelay(1u);
    }

    /* Ask BtI2STask to exit cleanly before disabling/deleting DMA & ringbuffer. */
    if ((NULL != s_i2s.taskHdl) || (0u != __atomic_load_n(&s_i2s.taskRunning, __ATOMIC_ACQUIRE)))
    {
        __atomic_store_n(&s_i2s.stopRequested, 1u, __ATOMIC_RELEASE);
        if (NULL != s_i2s.writeSem)
        {
            (void)xSemaphoreGive(s_i2s.writeSem);
        }
        for (uint32_t waitMs = 0u; waitMs < 200u; waitMs++)
        {
            if (0u == __atomic_load_n(&s_i2s.taskRunning, __ATOMIC_ACQUIRE))
            {
                break;
            }
            vTaskDelay(1u);
        }
    }

    BtAppI2s_Stop();

    if (NULL != s_i2s.ringbuf)
    {
        vRingbufferDelete(s_i2s.ringbuf);
        s_i2s.ringbuf = NULL;
    }
    if (NULL != s_i2s.writeSem)
    {
        vSemaphoreDelete(s_i2s.writeSem);
        s_i2s.writeSem = NULL;
    }
    if (BT_I2S_CHAN_OPENED == s_i2s.chanState)
    {
        ESP_ERROR_CHECK(i2s_del_channel(s_i2s.txChan));
        s_i2s.txChan = NULL;
        s_i2s.chanState = BT_I2S_CHAN_IDLE;
    }
}

void BtAppI2s_Reconfig(const esp_a2d_mcc_t *mcc)
{
    if (NULL == mcc)
    {
        return;
    }

    if (BT_I2S_CHAN_IDLE == s_i2s.chanState)
    {
        BtAppI2s_Open();
    }

    int sampleRate = BT_I2S_DEFAULT_SAMPLE_RATE;
    int chCount = 2;

    if (ESP_A2D_MCT_SBC == mcc->type)
    {
        sampleRate = 16000;
        if (mcc->cie.sbc_info.samp_freq & ESP_A2D_SBC_CIE_SF_48K)
        {
            sampleRate = 48000;
        }
        else if (mcc->cie.sbc_info.samp_freq & ESP_A2D_SBC_CIE_SF_44K)
        {
            sampleRate = 44100;
        }
        else if (mcc->cie.sbc_info.samp_freq & ESP_A2D_SBC_CIE_SF_32K)
        {
            sampleRate = 32000;
        }

        if (mcc->cie.sbc_info.ch_mode & ESP_A2D_SBC_CIE_CH_MODE_MONO)
        {
            chCount = 1;
        }
    }
    else if (ESP_A2D_MCT_M24 == mcc->type)
    {
        sampleRate = 44100;
        if (mcc->cie.m24_info.samp_freq2 & ESP_A2D_M24_CIE_SF2_48K)
        {
            sampleRate = 48000;
        }
        else if (mcc->cie.m24_info.samp_freq1 & ESP_A2D_M24_CIE_SF1_44K)
        {
            sampleRate = 44100;
        }
        else if (mcc->cie.m24_info.samp_freq1 & ESP_A2D_M24_CIE_SF1_32K)
        {
            sampleRate = 32000;
        }

        if (mcc->cie.m24_info.ch & ESP_A2D_M24_CIE_CH_1)
        {
            chCount = 1;
        }
    }
    else
    {
        ESP_LOGW(BT_I2S_TAG, "Unsupported A2DP codec type %u, keeping default I2S config", (unsigned)mcc->type);
        return;
    }

    const bool wasEnabled = (BT_I2S_CHAN_ENABLED == s_i2s.chanState);
    if (wasEnabled)
    {
        BtAppI2s_Stop();
    }

    i2s_std_clk_config_t clkCfg = I2S_STD_CLK_DEFAULT_CONFIG((uint32_t)sampleRate);
    i2s_std_slot_config_t slotCfg = BtAppI2s_MakeSlotCfg(chCount);
    ESP_ERROR_CHECK(i2s_channel_reconfig_std_clock(s_i2s.txChan, &clkCfg));
    ESP_ERROR_CHECK(i2s_channel_reconfig_std_slot(s_i2s.txChan, &slotCfg));

    ESP_LOGI(BT_I2S_TAG, "Reconfigured I2S: codec=%u, rate=%d Hz, ch=%d",
             (unsigned)mcc->type, sampleRate, chCount);

    if (wasEnabled)
    {
        ESP_ERROR_CHECK(i2s_channel_enable(s_i2s.txChan));
        s_i2s.chanState = BT_I2S_CHAN_ENABLED;
    }
}

size_t BtAppI2s_WriteData(const uint8_t *data, size_t size)
{
    if ((NULL == data) || (0u == size))
    {
        return 0u;
    }

    taskENTER_CRITICAL(&s_i2sMux);
    if ((!s_i2s.acceptData) || (NULL == s_i2s.ringbuf))
    {
        taskEXIT_CRITICAL(&s_i2sMux);
        return 0u;
    }
    s_i2s.activeWriters++;
    BtI2s_RbModeType mode = s_i2s.rbMode;
    taskEXIT_CRITICAL(&s_i2sMux);

    size_t written = 0u;
    size_t itemSize = 0u;

    if (BT_I2S_RB_DROPPING == mode)
    {
        vRingbufferGetInfo(s_i2s.ringbuf, NULL, NULL, NULL, NULL, &itemSize);
        if (itemSize <= BT_I2S_RINGBUF_PREFETCH)
        {
            taskENTER_CRITICAL(&s_i2sMux);
            s_i2s.rbMode = BT_I2S_RB_PROCESSING;
            taskEXIT_CRITICAL(&s_i2sMux);
        }
    }
    else
    {
        BaseType_t done = xRingbufferSend(s_i2s.ringbuf, (const void *)data, size, 0u);
        if (pdTRUE == done)
        {
            written = size;
            if (BT_I2S_RB_PREFETCHING == mode)
            {
                vRingbufferGetInfo(s_i2s.ringbuf, NULL, NULL, NULL, NULL, &itemSize);
                if (itemSize >= BT_I2S_RINGBUF_PREFETCH)
                {
                    taskENTER_CRITICAL(&s_i2sMux);
                    s_i2s.rbMode = BT_I2S_RB_PROCESSING;
                    taskEXIT_CRITICAL(&s_i2sMux);
                    (void)xSemaphoreGive(s_i2s.writeSem);
                }
            }
        }
        else
        {
            ESP_LOGW(BT_I2S_TAG, "Ringbuffer overflow -> dropping until prefetch watermark");
            taskENTER_CRITICAL(&s_i2sMux);
            s_i2s.rbMode = BT_I2S_RB_DROPPING;
            taskEXIT_CRITICAL(&s_i2sMux);
        }
    }

    taskENTER_CRITICAL(&s_i2sMux);
    s_i2s.activeWriters--;
    taskEXIT_CRITICAL(&s_i2sMux);

    return written;
}

#endif /* CONFIG_BT_AUDIO_ENABLE */
