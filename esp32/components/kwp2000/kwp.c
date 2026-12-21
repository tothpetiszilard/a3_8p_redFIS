/* Partial implementation of Keyword Protokoll */

#include "kwp.h"
#include "kwp_cfg.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sysStates.h"

#define KWP_SID_SESSION       (0x10u) // Start diagnostic session
#define KWP_SID_RECUID        (0x1Au) // Read ECU identification
#define KWP_SID_RDID          (0x21u) // Read data by local identifier
#define KWP_SID_RID           (0x31u) // Start routine by local identifier
#define KWP_SID_TESTERPRESENT (0x3Eu) // TesterPresent keepalive
#define KWP_SID_POSRESP       (0x40u)
#define KWP_SID_NEGRESP       (0x7Fu)
#define KWP_NRC_BUSY          (0x21u) // Busy - repeat request
#define KWP_NRC_RCRRP         (0x78u) // Request correctly received - response pending

typedef enum
{
    KWP_IDLE,
    KWP_INPROGRESS,
    KWP_WAITRESULT
} Kwp_StatusType;

typedef enum
{
    KWP_CONNECT   = 0x00u,
    KWP_INIT      = 0x01u,
    KWP_SESSION   = 0x10u,
    KWP_ECUID     = 0x1Au,
    KWP_READDID   = 0x21u,
    KWP_ROUTINE   = 0x31u,
    KWP_KEEPALIVE = 0x3Eu,
    KWP_READY     = 0x81u,
    KWP_CLOSE     = 0xFFu
} Kwp_StageType;

static portMUX_TYPE kwpMux = portMUX_INITIALIZER_UNLOCKED;
static TaskHandle_t kwpNotifyTaskHdl = NULL;
static Kwp_StatusType commandStatus = KWP_IDLE;
static Kwp_StageType  diagStage = KWP_CONNECT;
static uint8_t        didBuffer[12u];
static uint8_t        didDataValid = 0u;
static uint8_t        dataId = 1u;
static uint8_t        ecuId = 1u;
static uint8_t        retry = 0u;
static uint8_t        active = 0u;
static uint8_t        enabled = 0u;
static uint16_t       timeoutTicks = 0u;
static uint16_t       delayTicks = 0u;
static uint16_t       idleTicks = 0u;
static uint8_t        rcrrpCount = 0u;
static uint8_t        busyRetryCount = 0u;

static void Kwp_NotifyTask(void);
static void Kwp_StartSession(uint8_t sessionId);
static void Kwp_ReadEcuId(uint8_t idOption);
static void Kwp_StartRoutine(uint8_t rid, uint16_t rEntOpt);
static void Kwp_ReadData(uint8_t did);
static void Kwp_SendTesterPresent(void);

static void Kwp_NotifyTask(void)
{
    TaskHandle_t taskHdl = __atomic_load_n(&kwpNotifyTaskHdl, __ATOMIC_ACQUIRE);
    if (NULL != taskHdl)
    {
        xTaskNotifyGive(taskHdl);
    }
}

void Kwp_RegisterTask(void *taskHandle)
{
    __atomic_store_n(&kwpNotifyTaskHdl, (TaskHandle_t)taskHandle, __ATOMIC_RELEASE);
}

Kwp_ReturnType Kwp_Init(uint8_t ecu)
{
    Kwp_ReturnType retVal = KWP_ERR;
    taskENTER_CRITICAL(&kwpMux);
    if (0u == enabled)
    {
        ecuId = ecu;
        retry = 0u;
        active = 0u;
        enabled = 1u;
        didDataValid = 0u;
        timeoutTicks = 0u;
        delayTicks = 0u;
        idleTicks = 0u;
        rcrrpCount = 0u;
        busyRetryCount = 0u;
        commandStatus = KWP_IDLE;
        diagStage = KWP_CONNECT;
        retVal = KWP_OK;
    }
    taskEXIT_CRITICAL(&kwpMux);
    if (KWP_OK == retVal)
    {
        Kwp_NotifyTask();
    }
    return retVal;
}

Kwp_ReturnType Kwp_DeInit(void)
{
    Kwp_ReturnType retVal = KWP_ERR;
    uint8_t shouldClose = 0u;
    taskENTER_CRITICAL(&kwpMux);
    if (0u != enabled)
    {
        enabled = 0u;
        shouldClose = active;
        active = 0u;
        didDataValid = 0u;
        commandStatus = KWP_IDLE;
        diagStage = KWP_CONNECT;
        delayTicks = 0u;
        timeoutTicks = 0u;
        idleTicks = 0u;
        retVal = KWP_OK;
    }
    taskEXIT_CRITICAL(&kwpMux);
    if (0u != shouldClose)
    {
        Kwp_DisconnectTp();
    }
    return retVal;
}

Kwp_ReturnType Kwp_GetConnectionState(void)
{
    uint8_t isActive;
    taskENTER_CRITICAL(&kwpMux);
    isActive = active;
    taskEXIT_CRITICAL(&kwpMux);
    return (0u != isActive) ? KWP_OK : KWP_ERR;
}

Kwp_ReturnType Kwp_RequestData(uint8_t did)
{
    Kwp_ReturnType retVal = KWP_ERR;
    taskENTER_CRITICAL(&kwpMux);
    if ((KWP_READY == diagStage) && (KWP_IDLE == commandStatus))
    {
        dataId = did;
        didDataValid = 0u;
        busyRetryCount = 0u;
        diagStage = KWP_READDID;
        retVal = KWP_OK;
    }
    taskEXIT_CRITICAL(&kwpMux);
    if (KWP_OK == retVal)
    {
        Kwp_NotifyTask();
    }
    return retVal;
}

Kwp_ReturnType Kwp_GetDataFromECU(uint8_t * const dataPtr)
{
    Kwp_ReturnType retVal = KWP_ERR;
    uint8_t tmp;
    if (NULL == dataPtr)
    {
        return KWP_ERR;
    }
    taskENTER_CRITICAL(&kwpMux);
    if ((KWP_READY == diagStage) && (KWP_IDLE == commandStatus) && (0u != didDataValid))
    {
        for (tmp = 0u; tmp < sizeof(didBuffer); tmp++)
        {
            dataPtr[tmp] = didBuffer[tmp];
        }
        didDataValid = 0u;
        retVal = KWP_OK;
    }
    taskEXIT_CRITICAL(&kwpMux);
    return retVal;
}

void Kwp_Step(uint8_t tickElapsed)
{
    Kwp_StatusType status;
    Kwp_StageType stage;
    uint8_t isEnabled;
    uint8_t reqDid;
    uint8_t targetEcu;

    taskENTER_CRITICAL(&kwpMux);
    isEnabled = enabled;
    if (0u == isEnabled)
    {
        taskEXIT_CRITICAL(&kwpMux);
        return;
    }
    if ((0u != tickElapsed) && (delayTicks > 0u))
    {
        delayTicks--;
    }
    if (delayTicks > 0u)
    {
        taskEXIT_CRITICAL(&kwpMux);
        return;
    }
    status = commandStatus;
    stage = diagStage; /* Not thread-safe */
    reqDid = dataId; /* Not thread-safe */
    targetEcu = ecuId;
    taskEXIT_CRITICAL(&kwpMux);

    if (KWP_IDLE == status)
    {
        timeoutTicks = 0u;
        rcrrpCount = 0u;
        if (0u != SysStates_GetIgnition())
        {
            switch (stage)
            {
                case KWP_CONNECT:
                    if (KWP_TP_OK == Kwp_ConnectTp(targetEcu))
                    {
                        taskENTER_CRITICAL(&kwpMux);
                        commandStatus = KWP_INPROGRESS;
                        taskEXIT_CRITICAL(&kwpMux);
                    }
                    else
                    {
                        if (retry >= 10u)
                        {
                            retry = 0u;
                            delayTicks = KWP_CLOSE_DELAY_TICKS;
                        }
                        else
                        {
                            retry++;
                            delayTicks = KWP_RETRY_DELAY_TICKS;
                        }
                    }
                    break;
                case KWP_INIT:
                    Kwp_StartSession(0x89u);
                    break;
                case KWP_SESSION:
                    Kwp_ReadEcuId(0x9Bu);
                    break;
                case KWP_ECUID:
                    Kwp_StartRoutine(0xB8u, 0x0000u);
                    break;
                case KWP_ROUTINE:
                    taskENTER_CRITICAL(&kwpMux);
                    diagStage = KWP_READY;
                    idleTicks = 0u;
                    taskEXIT_CRITICAL(&kwpMux);
                    break;
                case KWP_READDID:
                    Kwp_ReadData(reqDid);
                    break;
                case KWP_READY:
                    if (0u != tickElapsed)
                    {
                        if (idleTicks >= KWP_KEEPALIVE_TICKS)
                        {
                            idleTicks = 0u;
                            Kwp_SendTesterPresent();
                        }
                        else
                        {
                            idleTicks++;
                        }
                    }
                    break;
                case KWP_CLOSE:
                    Kwp_DisconnectTp();
                    taskENTER_CRITICAL(&kwpMux);
                    active = 0u;
                    didDataValid = 0u;
                    retry = 0u;
                    diagStage = KWP_CONNECT;
                    delayTicks = KWP_CLOSE_DELAY_TICKS;
                    idleTicks = 0u;
                    taskEXIT_CRITICAL(&kwpMux);
                    break;
                default:
                    taskENTER_CRITICAL(&kwpMux);
                    diagStage = KWP_CLOSE;
                    taskEXIT_CRITICAL(&kwpMux);
                    break;
            }
        }
        else
        {
            if (KWP_CONNECT != stage)
            {
                Kwp_DisconnectTp();
                taskENTER_CRITICAL(&kwpMux);
                retry = 0u;
                diagStage = KWP_CONNECT;
                active = 0u;
                didDataValid = 0u;
                idleTicks = 0u;
                taskEXIT_CRITICAL(&kwpMux);
            }
        }
    }
    else if (0u != tickElapsed)
    {
        if (KWP_INPROGRESS == status)
        {
            if (KWP_TIMEOUT_1SEC <= timeoutTicks)
            {
                taskENTER_CRITICAL(&kwpMux);
                if (KWP_CONNECT == diagStage)
                {
                    commandStatus = KWP_IDLE;
                    delayTicks = KWP_RETRY_DELAY_TICKS;
                }
                else if (KWP_KEEPALIVE == diagStage)
                {
                    diagStage = KWP_READY;
                    commandStatus = KWP_IDLE;
                }
                else
                {
                    diagStage = KWP_CLOSE;
                    commandStatus = KWP_IDLE;
                }
                timeoutTicks = 0u;
                taskEXIT_CRITICAL(&kwpMux);
            }
            else
            {
                timeoutTicks++;
            }
        }
        else if (KWP_WAITRESULT == status)
        {
            if (KWP_TIMEOUT_5SECS <= timeoutTicks)
            {
                taskENTER_CRITICAL(&kwpMux);
                timeoutTicks = 0u;
                diagStage = KWP_CLOSE;
                commandStatus = KWP_IDLE;
                taskEXIT_CRITICAL(&kwpMux);
            }
            else
            {
                timeoutTicks++;
            }
        }
    }
}

void Kwp_Cyclic(void *pvParameters)
{
    (void)pvParameters;
    Kwp_Step(1u);
}

void Kwp_Receive(uint8_t * dataPtr, uint16_t len)
{
    uint8_t i = 0u;
    uint8_t notify = 0u;

    if ((NULL == dataPtr) || (len < 3u))
    {
        return;
    }

    /* Mask bit 15 of 2-byte KWP length header per VW TP2.0 §1.3 */
    const uint16_t kwpLen = (uint16_t)((((uint16_t)(dataPtr[0] & 0x7Fu)) << 8u) | dataPtr[1]);
    if ((kwpLen < 1u) || ((uint16_t)(len - 2u) < kwpLen))
    {
        return;
    }

    taskENTER_CRITICAL(&kwpMux);
    if (KWP_WAITRESULT == commandStatus)
    {
        const uint8_t rxSid = dataPtr[2];
        idleTicks = 0u;

        if ((uint8_t)(KWP_SID_POSRESP + (uint8_t)diagStage) == rxSid)
        {
            /* Positive response */
            if (KWP_READDID == diagStage)
            {
                if ((len >= (uint16_t)(4u + sizeof(didBuffer))) && (dataId == dataPtr[3u]))
                {
                    for (i = 0u; i < sizeof(didBuffer); i++)
                    {
                        didBuffer[i] = dataPtr[4u + i];
                    }
                    didDataValid = 1u;
                }
                diagStage = KWP_READY;
            }
            else if (KWP_KEEPALIVE == diagStage)
            {
                diagStage = KWP_READY;
            }
            busyRetryCount = 0u;
            rcrrpCount = 0u;
            timeoutTicks = 0u;
            commandStatus = KWP_IDLE;
            notify = 1u;
        }
        else if ((KWP_SID_NEGRESP == rxSid) && (kwpLen >= 3u) && (len >= 5u))
        {
            const uint8_t reqSid = dataPtr[3u];
            const uint8_t nrc = dataPtr[4u];

            if (((uint8_t)diagStage == reqSid) && (KWP_NRC_RCRRP == nrc))
            {
                /* 0x78 ResponsePending: refresh wait window up to bounded limit (§2.1) */
                if (rcrrpCount < KWP_MAX_RCRRP_COUNT)
                {
                    rcrrpCount++;
                    timeoutTicks = 0u;
                }
                else
                {
                    diagStage = KWP_CLOSE;
                    commandStatus = KWP_IDLE;
                    notify = 1u;
                }
            }
            else if (((uint8_t)diagStage == reqSid) && (KWP_NRC_BUSY == nrc) && (busyRetryCount < KWP_MAX_BUSY_RETRIES))
            {
                /* 0x21 BusyRepeatRequest: back off ~200 ms and retry (§2.1) */
                busyRetryCount++;
                delayTicks = KWP_BUSY_DELAY_TICKS;
                timeoutTicks = 0u;
                commandStatus = KWP_IDLE;
                notify = 1u;
            }
            else if (KWP_SESSION == diagStage)
            {
                /* Some ECUs reject 10 89 if already in default session — continue (§3.1) */
                commandStatus = KWP_IDLE;
                notify = 1u;
            }
            else if ((KWP_ROUTINE == diagStage) || (KWP_READDID == diagStage) || (KWP_KEEPALIVE == diagStage))
            {
                /* Unsupported routine or group: return to READY instead of bricking KWP */
                diagStage = KWP_READY;
                busyRetryCount = 0u;
                commandStatus = KWP_IDLE;
                notify = 1u;
            }
            else
            {
                diagStage = KWP_CLOSE;
                commandStatus = KWP_IDLE;
                notify = 1u;
            }
        }
        else
        {
            /* Unexpected response */
            diagStage = KWP_CLOSE;
            commandStatus = KWP_IDLE;
            notify = 1u;
        }
    }
    taskEXIT_CRITICAL(&kwpMux);

    if (0u != notify)
    {
        Kwp_NotifyTask();
    }
}

void Kwp_TxConfirmation(uint8_t result)
{
    uint8_t notify = 0u;
    taskENTER_CRITICAL(&kwpMux);
    if ((KWP_TP_ERR != result) && (KWP_INPROGRESS == commandStatus))
    {
        timeoutTicks = 0u;
        if (KWP_CONNECT == diagStage)
        {
            diagStage = KWP_INIT;
            commandStatus = KWP_IDLE;
            active = 1u;
            retry = 0u;
            idleTicks = 0u;
            notify = 1u;
        }
        else
        {
            commandStatus = KWP_WAITRESULT;
        }
    }
    else if (KWP_TP_ERR == result)
    {
        commandStatus = KWP_IDLE;
        retry = 0u;
        diagStage = KWP_CONNECT;
        active = 0u;
        didDataValid = 0u;
        timeoutTicks = 0u;
        delayTicks = KWP_RETRY_DELAY_TICKS;
        notify = 1u;
    }
    taskEXIT_CRITICAL(&kwpMux);

    if (0u != notify)
    {
        Kwp_NotifyTask();
    }
}

static void Kwp_StartSession(uint8_t sessionId)
{
    uint8_t msg[4];
    msg[0] = 0x00u;
    msg[1] = 0x02u;
    msg[2] = KWP_SID_SESSION;
    msg[3] = sessionId;
    if (KWP_TP_OK == Kwp_SendTp(msg))
    {
        taskENTER_CRITICAL(&kwpMux);
        commandStatus = KWP_INPROGRESS;
        diagStage = KWP_SESSION;
        timeoutTicks = 0u;
        idleTicks = 0u;
        taskEXIT_CRITICAL(&kwpMux);
    }
}

static void Kwp_ReadEcuId(uint8_t idOption)
{
    uint8_t msg[4];
    msg[0] = 0x00u;
    msg[1] = 0x02u;
    msg[2] = KWP_SID_RECUID;
    msg[3] = idOption;
    if (KWP_TP_OK == Kwp_SendTp(msg))
    {
        taskENTER_CRITICAL(&kwpMux);
        commandStatus = KWP_INPROGRESS;
        diagStage = KWP_ECUID;
        timeoutTicks = 0u;
        idleTicks = 0u;
        taskEXIT_CRITICAL(&kwpMux);
    }
}

static void Kwp_StartRoutine(uint8_t rid, uint16_t rEntOpt)
{
    uint8_t msg[6];
    msg[0] = 0x00u;
    msg[1] = 0x04u;
    msg[2] = KWP_SID_RID;
    msg[3] = rid;
    msg[4] = (uint8_t)rEntOpt;
    msg[5] = (uint8_t)((uint16_t)rEntOpt >> 8u);
    if (KWP_TP_OK == Kwp_SendTp(msg))
    {
        taskENTER_CRITICAL(&kwpMux);
        commandStatus = KWP_INPROGRESS;
        diagStage = KWP_ROUTINE;
        timeoutTicks = 0u;
        idleTicks = 0u;
        taskEXIT_CRITICAL(&kwpMux);
    }
}

static void Kwp_ReadData(uint8_t did)
{
    uint8_t msg[4];
    msg[0] = 0x00u;
    msg[1] = 0x02u;
    msg[2] = KWP_SID_RDID;
    msg[3] = did;
    if (KWP_TP_OK == Kwp_SendTp(msg))
    {
        taskENTER_CRITICAL(&kwpMux);
        commandStatus = KWP_INPROGRESS;
        diagStage = KWP_READDID;
        timeoutTicks = 0u;
        idleTicks = 0u;
        taskEXIT_CRITICAL(&kwpMux);
    }
}

static void Kwp_SendTesterPresent(void)
{
    uint8_t msg[3];
    msg[0] = 0x00u;
    msg[1] = 0x01u;
    msg[2] = KWP_SID_TESTERPRESENT;
    if (KWP_TP_OK == Kwp_SendTp(msg))
    {
        taskENTER_CRITICAL(&kwpMux);
        commandStatus = KWP_INPROGRESS;
        diagStage = KWP_KEEPALIVE;
        timeoutTicks = 0u;
        idleTicks = 0u;
        taskEXIT_CRITICAL(&kwpMux);
    }
}

