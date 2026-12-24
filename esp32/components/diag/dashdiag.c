/* Emulation of Tester which communicates to Dashboard */

#include "dashdiag.h"

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"



typedef struct
{
    TickType_t timestamp;
    uint8_t data[3u];
    uint8_t valid;
} DashDiag_ChannelType;

static portMUX_TYPE dashDiagMux = portMUX_INITIALIZER_UNLOCKED;
static DashDiag_ChannelType channels[DASHDIAG_CH_MAX];

static const uint8_t ChIdxToDid[DASHDIAG_CH_MAX] = 
{
    [DASHDIAG_CH_VEHICLESPEED] = 1u,
    [DASHDIAG_CH_ENGINESPEED] = 1u,
    [DASHDIAG_CH_OILPRESSURE] = 1u,
    [DASHDIAG_CH_COOLANTTEMP] = 3u,
    [DASHDIAG_CH_FUELLEVEL1] = 26u,
    [DASHDIAG_CH_FUELLEVEL2] = 26u,
};
static const uint8_t ChIdxToDidOffset[DASHDIAG_CH_MAX] = 
{
    [DASHDIAG_CH_VEHICLESPEED] = 0u,
    [DASHDIAG_CH_ENGINESPEED] = 1u,
    [DASHDIAG_CH_OILPRESSURE] = 2u,
    [DASHDIAG_CH_COOLANTTEMP] = 0u,
    [DASHDIAG_CH_FUELLEVEL1] = 1u,
    [DASHDIAG_CH_FUELLEVEL2] = 3u,
};

static void DashDiag_HandleDid(uint8_t * buffer, uint8_t actualDid);

Diag_ReturnType DashDiag_Init(void)
{
    return Diag_Init(0x07u, DashDiag_HandleDid);
}

Diag_ReturnType DashDiag_GetChData(const DashDiag_ChannelIdType ch, uint8_t * dataPtr, uint32_t timeout)
{
    Diag_ReturnType retVal = DIAG_ERR;
    const TickType_t sysTime = xTaskGetTickCount();
    const TickType_t maxAgeTicks = pdMS_TO_TICKS(timeout);
    uint8_t i = 0u;
    if ((ch < DASHDIAG_CH_MAX) && (NULL != dataPtr))
    {
        taskENTER_CRITICAL(&dashDiagMux);
        if ((0u != channels[ch].valid) && ((TickType_t)(sysTime - channels[ch].timestamp) < maxAgeTicks))
        {
            for (i = 0u; i < 3u; i++)
            {
                dataPtr[i] = channels[ch].data[i];
            }
            retVal = DIAG_OK;
        }
        taskEXIT_CRITICAL(&dashDiagMux);

        if (DIAG_OK != retVal)
        {
            // Data is too old or never received
            if (DIAG_OK == Diag_ReqDid(ChIdxToDid[ch]))
            {
                retVal = DIAG_PENDING;
            }
        }
    }
    return retVal;
}

static void DashDiag_HandleDid(uint8_t * buffer, uint8_t actualDid)
{
    const TickType_t timestamp = xTaskGetTickCount();
    uint8_t ch, offset, b;
    for (ch = 0u; ch < DASHDIAG_CH_MAX; ch++)
    {
        if (actualDid == ChIdxToDid[ch])
        {
            for (offset = 0u; offset < 4u; offset++)
            {
                if (offset == ChIdxToDidOffset[ch])
                {
                    taskENTER_CRITICAL(&dashDiagMux);
                    for (b = 0u; b < 3u; b++)
                    {
                        channels[ch].data[b] = buffer[(offset * 3u) + b];
                    }
                    channels[ch].timestamp = timestamp;
                    channels[ch].valid = 1u;
                    taskEXIT_CRITICAL(&dashDiagMux);
                }
            }
        }
    }
}

