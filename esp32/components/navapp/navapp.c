/* Emulation of Dashboard which communicates to Navigation */

#include "navapp.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "navapp_cfg.h"

#define NAVAPP_KEY_OFF        (2)
#define NAVAPP_KL15_ON        (1)
#define NAVAPP_TICK_PERIOD_MS (10u)
#define NAVAPP_INIT_DELAY_MS  (3600u)
#define NAVAPP_INIT_TICKS     ((uint16_t)(NAVAPP_INIT_DELAY_MS / NAVAPP_TICK_PERIOD_MS))

#ifdef TEST
#define NAVAPP_LOCK()   do {} while (0)
#define NAVAPP_UNLOCK() do {} while (0)
#else
static portMUX_TYPE navAppMux = portMUX_INITIALIZER_UNLOCKED;
#define NAVAPP_LOCK()   taskENTER_CRITICAL(&navAppMux)
#define NAVAPP_UNLOCK() taskEXIT_CRITICAL(&navAppMux)
#endif

typedef enum
{
    NAVAPP_INIT = 0,
    NAVAPP_PWRSTATE = 1,
    NAVAPP_IDREQ = 2,
    NAVAPP_PAGEREQ = 3,
    NAVAPP_STATUS = 4,
    NAVAPP_SEND2E = 5,
    NAVAPP_WRITE = 6,
    NAVAPP_READY = 7,
    NAVAPP_WAIT,
    NAVAPP_SUSPEND,
    NAVAPP_SHUTDOWN
} NavApp_StateType;

static uint8_t ignitionState = NAVAPP_KL15_ON;
static NavApp_StateType appState = NAVAPP_INIT;
static uint8_t waitForAck = 0u;
static uint8_t retryCnt = 0u;
static uint16_t initTimeout = 0u;
static uint8_t reqPageId = 0u;
static uint8_t reqResp = 0xC0u;
static uint8_t routingBuffer[256];
static uint16_t routingBufferLen = 0u;

// Rx
static void NavApp_HandlePwrReport(uint8_t val);
static void NavApp_HandleDashIDReq(void);
static void NavApp_HandleReqMfaPage(uint8_t * val);
static void NavApp_HandleReqArea(uint8_t * request);
// Tx
static void NavApp_SendPwrState(void);
static void NavApp_SendDashID(void);
static void NavApp_ReqMfaPageResp(void);
static void NavApp_ReqAreaResponse(void);
static void NavApp_Send2E(void);

void NavApp_Init(void)
{
    NAVAPP_LOCK();
    appState = NAVAPP_INIT;
    waitForAck = 0u;
    retryCnt = 0u;
    initTimeout = 0u;
    reqResp = 0xC0u;
    reqPageId = 0u;
    routingBufferLen = 0u;
    NAVAPP_UNLOCK();
}

void NavApp_Cyclic(void *pvParameters)
{
    (void)pvParameters;
    NavApp_StateType state;
    uint8_t waiting;

    NAVAPP_LOCK();
    waiting = waitForAck;
    state = appState;
    NAVAPP_UNLOCK();

    if (0u == waiting)
    {
        if (0u != NAVAPP_GETIGNITION())
        {
            switch (state)
            {
                case NAVAPP_INIT:
                    if (initTimeout < NAVAPP_INIT_TICKS)
                    {
                        initTimeout++;
                    }
                    else
                    {
                        initTimeout = 0u;
                        NAVAPP_LOCK();
                        if (NAVAPP_INIT == appState)
                        {
                            appState = NAVAPP_PWRSTATE;
                        }
                        NAVAPP_UNLOCK();
                    }
                    break;
                case NAVAPP_PWRSTATE:
                    NavApp_SendPwrState();
                    break;
                case NAVAPP_IDREQ:
                    NavApp_SendDashID();
                    break;
                case NAVAPP_PAGEREQ:
                    NavApp_ReqMfaPageResp();
                    break;
                case NAVAPP_STATUS:
                    NavApp_ReqAreaResponse();
                    break;
                case NAVAPP_SEND2E:
                    NavApp_Send2E();
                    break;
                case NAVAPP_WRITE:
                {
                    uint16_t pendingLen;
                    NAVAPP_LOCK();
                    pendingLen = routingBufferLen;
                    NAVAPP_UNLOCK();
                    if (pendingLen != 0u)
                    {
                        if (VWTP_OK == NAVAPP_DASHAPP_SENDTP(routingBuffer, pendingLen))
                        {
                            NAVAPP_LOCK();
                            routingBufferLen = 0u;
                            NAVAPP_UNLOCK();
                        }
                    }
                    break;
                }
                default:
                    break;
            }
        }
        else
        {
            if (NAVAPP_INIT != state)
            {
                NAVAPP_DISCONNECT();
                NAVAPP_LOCK();
                appState = NAVAPP_INIT;
                waitForAck = 0u;
                initTimeout = 0u;
                routingBufferLen = 0u;
                NAVAPP_UNLOCK();
            }
        }
    }
}

NavApp_ReturnType NavApp_Pause(void)
{
    NavApp_ReturnType retVal = NAVAPP_ERR;
    NAVAPP_LOCK();
    if ((0u == routingBufferLen) && ((NAVAPP_READY == appState) || (NAVAPP_WRITE == appState)))
    {
        if (0x84u != reqResp)
        {
            reqResp = 0x84u; // Busy, do not send
            appState = NAVAPP_STATUS;
        }
        retVal = NAVAPP_OK;
    }
    NAVAPP_UNLOCK();
    return retVal;
}

NavApp_ReturnType NavApp_Continue(void)
{
    NavApp_ReturnType retVal = NAVAPP_ERR;
    NAVAPP_LOCK();
    if (NAVAPP_SUSPEND == appState)
    {
        reqResp = 0x85u; // ready, clear to send
        appState = NAVAPP_STATUS;
        retVal = NAVAPP_OK;
    }
    NAVAPP_UNLOCK();
    return retVal;
}

NavApp_ReturnType NavApp_GetRxStatus(void)
{
    uint16_t pendingLen;
    NAVAPP_LOCK();
    pendingLen = routingBufferLen;
    NAVAPP_UNLOCK();
    return (0u == pendingLen) ? NAVAPP_OK : NAVAPP_BUSY;
}

NavApp_ReturnType NavApp_GetStatus(void)
{
    NavApp_ReturnType retVal = NAVAPP_ERR;
    NavApp_StateType state;
    NAVAPP_LOCK();
    state = appState;
    NAVAPP_UNLOCK();

    if (NAVAPP_READY == state)
    {
        retVal = NAVAPP_OK;
    }
    else if (NAVAPP_WRITE == state)
    {
        retVal = NAVAPP_BUSY;
    }
    else if (NAVAPP_SUSPEND == state)
    {
        retVal = NAVAPP_PAUSE;
    }
    return retVal;
}

void NavApp_TxConfirmation(uint8_t result)
{
    NAVAPP_LOCK();
    if (VWTP_OK == result)
    {
        waitForAck = 0u;
    }
    else if (VWTP_ERR == result)
    {
        appState = NAVAPP_INIT;
        waitForAck = 0u;
    }
    NAVAPP_UNLOCK();
}

void NavApp_Receive(uint8_t * dataPtr, uint16_t len)
{
    uint16_t cpyCnt = 0u;
    if ((NULL == dataPtr) || (0u == len))
    {
        return;
    }
    switch (dataPtr[0])
    {
        case NAVAPP_CMD_PWRREPORT:
            if (len >= 2u)
            {
                NavApp_HandlePwrReport(dataPtr[1]);
            }
            break;
        case NAVAPP_CMD_IDREQ:
            NavApp_HandleDashIDReq();
            break;
        case NAVAPP_CMD_PAGEREQ:
            if (len >= 4u)
            {
                NavApp_HandleReqMfaPage(&dataPtr[1]);
            }
            break;
        case NAVAPP_CMD_2F_RESP:
            NAVAPP_LOCK();
            appState = NAVAPP_READY;
            NAVAPP_UNLOCK();
            break;
        case NAVAPP_CMD_REQAREA:
        {
            NavApp_StateType reqState;
            NAVAPP_LOCK();
            reqState = appState;
            NAVAPP_UNLOCK();
            if ((NAVAPP_WRITE != reqState) && (len >= 3u))
            {
                NavApp_HandleReqArea(&dataPtr[1]);
                break;
            }
        }
            /* fall through */
        case NAVAPP_CMD_WRITE:
        case NAVAPP_CMD_SHOW:
        case NAVAPP_CMD_CLEAR:
        {
            NavApp_StateType state;
            uint16_t pendingLen;
            NAVAPP_LOCK();
            state = appState;
            pendingLen = routingBufferLen;
            NAVAPP_UNLOCK();

            if ((NAVAPP_WRITE == state) && (0u == pendingLen))
            {
                if ((VWTP_OK != NAVAPP_DASHAPP_SENDTP(dataPtr, len)) && (len <= sizeof(routingBuffer)))
                {
                    NAVAPP_LOCK();
                    for (cpyCnt = 0u; cpyCnt < len; cpyCnt++)
                    {
                        routingBuffer[cpyCnt] = dataPtr[cpyCnt];
                    }
                    routingBufferLen = len;
                    NAVAPP_UNLOCK();
                }
            }
            else if (NAVAPP_WRITE == state)
            {
                NAVAPP_DISCONNECT();
                NAVAPP_LOCK();
                appState = NAVAPP_INIT;
                waitForAck = 0u;
                routingBufferLen = 0u;
                NAVAPP_UNLOCK();
            }
            break;
        }
        case NAVAPP_CMD_ERR:
            NAVAPP_DISCONNECT();
            NAVAPP_LOCK();
            appState = NAVAPP_INIT;
            waitForAck = 0u;
            routingBufferLen = 0u;
            NAVAPP_UNLOCK();
            break;
        default:
            break;
    }
}

static void NavApp_HandleReqArea(uint8_t * request)
{
    NAVAPP_LOCK();
    if (0u != (request[1] & 0x80u))
    {
        if (NAVAPP_STATUS != appState)
        {
            if (NAVAPP_READY != appState)
            {
                reqResp = 0x05u; // Preparation, wait for 2E
                appState = NAVAPP_STATUS;
            }
            else
            {
                reqResp = 0x84u; // Busy, wait for 0x85
                appState = NAVAPP_STATUS;
            }
        }
    }
    else
    {
        if ((NAVAPP_READY == appState) && (0x85u == reqResp))
        {
            appState = NAVAPP_WRITE;
        }
        else
        {
            appState = NAVAPP_WAIT;
        }
    }
    NAVAPP_UNLOCK();
}

static void NavApp_SendPwrState(void)
{
    uint8_t msg[2];
    msg[0] = NAVAPP_CMD_PWRSTATE;
    msg[1] = ignitionState;
    if (VWTP_OK == NAVAPP_SENDTP(msg, sizeof(msg)))
    {
        NAVAPP_LOCK();
        waitForAck = 1u;
        appState = NAVAPP_WAIT;
        NAVAPP_UNLOCK();
    }
    else
    {
        if (retryCnt > 3u)
        {
            NAVAPP_LOCK();
            appState = NAVAPP_INIT;
            NAVAPP_UNLOCK();
            retryCnt = 0u;
        }
        else
        {
            retryCnt++;
        }
    }
}

static void NavApp_ReqMfaPageResp(void)
{
    uint8_t msg[4];
    uint8_t pageId;
    NAVAPP_LOCK();
    pageId = reqPageId;
    NAVAPP_UNLOCK();

    msg[0] = NAVAPP_CMD_PAGERESP;
    msg[1] = 0x3Bu;
    msg[2] = 0xA0u;
    msg[3] = pageId;
    if (VWTP_OK == NAVAPP_SENDTP(msg, sizeof(msg)))
    {
        NAVAPP_LOCK();
        waitForAck = 1u;
        appState = NAVAPP_WAIT;
        NAVAPP_UNLOCK();
    }
}

static void NavApp_SendDashID(void)
{
    uint8_t msg[12];
    msg[0] = NAVAPP_CMD_ID;
    msg[1] = 0x20u;
    msg[2] = 0x0Bu;
    msg[3] = 0x50u;
    msg[4] = 0x07u;
    msg[5] = 0x29u;
    msg[6] = 0x50u;
    msg[7] = 0x30u;
    msg[8] = 0x39u;
    msg[9] = 0x00u;
    msg[10] = 0x30u;
    msg[11] = 0x00u;
    if (VWTP_OK == NAVAPP_SENDTP(msg, sizeof(msg)))
    {
        NAVAPP_LOCK();
        waitForAck = 1u;
        appState = NAVAPP_WAIT;
        NAVAPP_UNLOCK();
    }
}

static void NavApp_ReqAreaResponse(void)
{
    uint8_t msg[2];
    uint8_t resp;
    NAVAPP_LOCK();
    resp = reqResp;
    NAVAPP_UNLOCK();

    msg[0] = NAVAPP_CMD_REQSTATUS;
    msg[1] = resp;
    if (VWTP_OK == NAVAPP_SENDTP(msg, sizeof(msg)))
    {
        NAVAPP_LOCK();
        waitForAck = 1u;
        if (0x05u == resp)
        {
            appState = NAVAPP_SEND2E;
        }
        else if (0x84u == resp)
        {
            appState = NAVAPP_SUSPEND;
        }
        else if (0x85u == resp)
        {
            appState = NAVAPP_WRITE;
        }
        else
        {
            appState = NAVAPP_WAIT;
        }
        NAVAPP_UNLOCK();
    }
}

static void NavApp_Send2E(void)
{
    uint8_t msg[1];
    msg[0] = NAVAPP_CMD_2E_REQ;
    if (VWTP_OK == NAVAPP_SENDTP(msg, sizeof(msg)))
    {
        NAVAPP_LOCK();
        waitForAck = 1u;
        appState = NAVAPP_WAIT;
        NAVAPP_UNLOCK();
    }
}

static void NavApp_HandlePwrReport(uint8_t val)
{
    (void)val;
}

static void NavApp_HandleReqMfaPage(uint8_t * val)
{
    if ((val[0] == 0x3Bu) && (val[1] == 0xA0u))
    {
        NAVAPP_LOCK();
        reqPageId = val[2]; // store pageID for the response
        appState = NAVAPP_PAGEREQ;
        NAVAPP_UNLOCK();
    }
}

static void NavApp_HandleDashIDReq(void)
{
    NAVAPP_LOCK();
    appState = NAVAPP_IDREQ;
    NAVAPP_UNLOCK();
}

