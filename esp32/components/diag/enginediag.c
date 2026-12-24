/* Emulation of Tester which communicates to Engine controller */

#include "enginediag.h"
#include "kwp.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"

typedef struct
{
    TickType_t timestamp;
    uint8_t data[3u];
    uint8_t valid;
} EngineDiag_ChannelType;

static portMUX_TYPE engineDiagMux = portMUX_INITIALIZER_UNLOCKED;
static EngineDiag_ChannelType channels[ENGINEDIAG_CH_MAX];

static const uint8_t ChIdxToDid[ENGINEDIAG_CH_MAX] = 
{
    [ENGINEDIAG_CH_COOLANTTEMP1] = 1u,
    [ENGINEDIAG_CH_DURMI1] = 1u,
    [ENGINEDIAG_CH_QMI1] = 1u,
    [ENGINEDIAG_CH_ENGINESPEED1] = 1u,
    [ENGINEDIAG_CH_FUELTEMP] = 7u,
    [ENGINEDIAG_CH_IATTEMP7] = 7u,
    [ENGINEDIAG_CH_COOLANTTEMP7] = 7u,
    [ENGINEDIAG_CH_OILTEMP] = 29u,
    [ENGINEDIAG_CH_ENGINETEMP62] = 62u,
    [ENGINEDIAG_CH_COOLERTEMP62] = 62u,
    [ENGINEDIAG_CH_AMBITEMP62] = 62u,
    [ENGINEDIAG_CH_IATTEMP62] = 62u,
    [ENGINEDIAG_CH_EGTEMP67] = 67u,
    [ENGINEDIAG_CH_EGTEMP74] = 74u,
    [ENGINEDIAG_CH_LAMBDA74] = 74u,
};
static const uint8_t ChIdxToDidOffset[ENGINEDIAG_CH_MAX] = 
{
    [ENGINEDIAG_CH_COOLANTTEMP1] = 3u,
    [ENGINEDIAG_CH_DURMI1] = 2u,
    [ENGINEDIAG_CH_QMI1] = 1u,
    [ENGINEDIAG_CH_ENGINESPEED1] = 0u,
    [ENGINEDIAG_CH_FUELTEMP] = 0u,
    [ENGINEDIAG_CH_IATTEMP7] = 2u,
    [ENGINEDIAG_CH_COOLANTTEMP7] = 3u,
    [ENGINEDIAG_CH_OILTEMP] = 0u,
    [ENGINEDIAG_CH_ENGINETEMP62] = 0u,
    [ENGINEDIAG_CH_COOLERTEMP62] = 1u,
    [ENGINEDIAG_CH_AMBITEMP62] = 2u,
    [ENGINEDIAG_CH_IATTEMP62] = 3u,
    [ENGINEDIAG_CH_EGTEMP67] = 0u,
    [ENGINEDIAG_CH_EGTEMP74] = 1u,
    [ENGINEDIAG_CH_LAMBDA74] = 2u
};

static void EngineDiag_HandleDid(uint8_t * buffer, uint8_t actualDid);

Diag_ReturnType EngineDiag_Init(void)
{
    return Diag_Init(0x01u, EngineDiag_HandleDid);
}


Diag_ReturnType EngineDiag_GetChData(const EngineDiag_ChannelIdType ch, uint8_t * dataPtr, uint32_t timeout)
{
    Diag_ReturnType retVal = DIAG_ERR;
    const TickType_t sysTime = xTaskGetTickCount();
    const TickType_t maxAgeTicks = pdMS_TO_TICKS(timeout);
    uint8_t i = 0u;
    if ((ch < ENGINEDIAG_CH_MAX) && (NULL != dataPtr))
    {
        taskENTER_CRITICAL(&engineDiagMux);
        if ((0u != channels[ch].valid) && ((TickType_t)(sysTime - channels[ch].timestamp) < maxAgeTicks))
        {
            for (i = 0u; i < 3u; i++)
            {
                dataPtr[i] = channels[ch].data[i];
            }
            retVal = DIAG_OK;
        }
        taskEXIT_CRITICAL(&engineDiagMux);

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

static void EngineDiag_HandleDid(uint8_t * buffer, uint8_t actualDid)
{
    const TickType_t timestamp = xTaskGetTickCount();
    uint8_t ch, offset, b;
    for (ch = 0u; ch < ENGINEDIAG_CH_MAX; ch++)
    {
        if (actualDid == ChIdxToDid[ch])
        {
            for (offset = 0u; offset < 4u; offset++)
            {
                if (offset == ChIdxToDidOffset[ch])
                {
                    taskENTER_CRITICAL(&engineDiagMux);
                    for (b = 0u; b < 3u; b++)
                    {
                        channels[ch].data[b] = buffer[(offset * 3u) + b];
                    }
                    channels[ch].timestamp = timestamp;
                    channels[ch].valid = 1u;
                    taskEXIT_CRITICAL(&engineDiagMux);
                }
            }
        }
    }
}

