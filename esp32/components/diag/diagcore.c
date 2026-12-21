#include "diagcore.h"
#include "kwp.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define DIAG_READ_RETRY_TICKS (100u) /* 100 * 10 ms = 1000 ms */

typedef enum
{
    DIAG_IDLE,
    DIAG_REQ,
    DIAG_READ
} Diag_State;

static portMUX_TYPE diagMux = portMUX_INITIALIZER_UNLOCKED;
static TaskHandle_t diagNotifyTaskHdl = NULL;
static Diag_State state = DIAG_IDLE;
static uint8_t actualDid = 0u;
static uint16_t errCnt = 0u;
static Diag_CallbackType *callback = NULL;

void Diag_RegisterTask(void *taskHandle)
{
    __atomic_store_n(&diagNotifyTaskHdl, (TaskHandle_t)taskHandle, __ATOMIC_RELEASE);
    Kwp_RegisterTask(taskHandle);
}

Diag_ReturnType Diag_ReqDid(uint8_t did)
{
    Diag_ReturnType retVal = DIAG_ERR;
    taskENTER_CRITICAL(&diagMux);
    if (DIAG_IDLE == state)
    {
        actualDid = did;
        errCnt = 0u;
        state = DIAG_REQ;
        retVal = DIAG_OK;
    }
    taskEXIT_CRITICAL(&diagMux);

    if (DIAG_OK == retVal)
    {
        TaskHandle_t taskHdl = __atomic_load_n(&diagNotifyTaskHdl, __ATOMIC_ACQUIRE);
        if (NULL != taskHdl)
        {
            xTaskNotifyGive(taskHdl);
        }
    }
    return retVal;
}

void Diag_Step(uint8_t tickElapsed)
{
    uint8_t didBuffer[4u * 3u];
    Diag_State currState;
    uint8_t currDid;
    Diag_CallbackType *currCb;

    taskENTER_CRITICAL(&diagMux);
    currState = state;
    currDid = actualDid;
    currCb = callback;
    taskEXIT_CRITICAL(&diagMux);

    switch (currState)
    {
        case DIAG_IDLE:
            break;
        case DIAG_REQ:
            if (KWP_OK == Kwp_RequestData(currDid))
            {
                taskENTER_CRITICAL(&diagMux);
                errCnt = 0u;
                state = DIAG_READ;
                taskEXIT_CRITICAL(&diagMux);
            }
            break;
        case DIAG_READ:
            if (KWP_OK == Kwp_GetDataFromECU(didBuffer))
            {
                if (NULL != currCb)
                {
                    currCb(didBuffer, currDid);
                }
                taskENTER_CRITICAL(&diagMux);
                errCnt = 0u;
                state = DIAG_IDLE;
                taskEXIT_CRITICAL(&diagMux);
            }
            else if (0u != tickElapsed)
            {
                taskENTER_CRITICAL(&diagMux);
                if (errCnt >= DIAG_READ_RETRY_TICKS)
                {
                    errCnt = 0u;
                    state = DIAG_REQ; // re-request
                }
                else
                {
                    errCnt++;
                }
                taskEXIT_CRITICAL(&diagMux);
            }
            break;
        default:
            break;
    }
}

void Diag_Cyclic(void *pvParameters)
{
    (void)pvParameters;
    Diag_Step(1u);
}

Diag_ReturnType Diag_Init(uint8_t ecuId, Diag_CallbackType *cb)
{
    Diag_ReturnType retVal = DIAG_ERR;
    if (KWP_OK == Kwp_Init(ecuId))
    {
        taskENTER_CRITICAL(&diagMux);
        state = DIAG_IDLE;
        errCnt = 0u;
        callback = cb;
        taskEXIT_CRITICAL(&diagMux);
        retVal = DIAG_OK;
    }
    return retVal;
}

Diag_ReturnType Diag_DeInit(void)
{
    Diag_ReturnType retVal = DIAG_ERR;
    uint8_t canDeInit = 0u;
    taskENTER_CRITICAL(&diagMux);
    if (DIAG_IDLE == state)
    {
        callback = NULL;
        canDeInit = 1u;
    }
    taskEXIT_CRITICAL(&diagMux);

    if (0u != canDeInit)
    {
        (void)Kwp_DeInit();
        retVal = DIAG_OK;
    }
    return retVal;
}
