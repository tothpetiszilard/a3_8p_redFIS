/* Emulation of Navigation which communicates to Dash */

#include "dashapp.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "dashapp_cfg.h"

#define DASHAPP_KEY_OFF        (2)
#define DASHAPP_KL15_ON        (1)
#define DASHAPP_TICK_PERIOD_MS (10u)
#define DASHAPP_INIT_DELAY_MS  (3600u)
#define DASHAPP_INIT_TICKS     ((uint16_t)(DASHAPP_INIT_DELAY_MS / DASHAPP_TICK_PERIOD_MS))

#ifdef TEST
#define DASHAPP_LOCK()   do {} while (0)
#define DASHAPP_UNLOCK() do {} while (0)
#else
static portMUX_TYPE dashAppMux = portMUX_INITIALIZER_UNLOCKED;
#define DASHAPP_LOCK()   taskENTER_CRITICAL(&dashAppMux)
#define DASHAPP_UNLOCK() taskEXIT_CRITICAL(&dashAppMux)
#endif

typedef enum
{
    DASHAPP_INIT = 0,
    DASHAPP_PWRSTATE = 1,
    DASHAPP_IDREQ = 2,
    DASHAPP_PAGEREQ = 3,
    DASHAPP_GETSTATUS = 4,
    DASHAPP_SEND2F = 5,
    DASHAPP_PREWRITE = 6,
    DASHAPP_SHOW = 7,
    DASHAPP_WRITE = 8,
    DASHAPP_READY = 9,
    DASHAPP_CLEAR = 10,
    DASHAPP_WAIT,
    DASHAPP_SUSPEND,
    DASHAPP_SHUTDOWN
} DashApp_StateType;

static uint8_t ignitionState = DASHAPP_KL15_ON;
static DashApp_StateType appState = DASHAPP_INIT;
static uint8_t waitForAck = 0u;
static uint8_t retryCnt = 0u;
static uint16_t initTimeout = 0u;
static char DashApp_FixASCII(char c);

static DashApp_ContentType dspContent;

// Rx
static void DashApp_HandlePwrState(uint8_t val);
static void DashApp_HandleDashID(uint8_t * data);
static void DashApp_HandleReqStatus(uint8_t val);
// Tx
static void DashApp_SendPwrReport(void);
static void DashApp_GetDashID(void);
static void DashApp_ReqMfaPage(uint8_t pageId);
static void DashApp_ReqArea(uint8_t startX, uint8_t startY, uint8_t endX, uint8_t endY, uint8_t response);
static void DashApp_Write(void);
static void DashApp_Send2FResp(void);
static void DashApp_Show(void);
static void DashApp_InitDisplay(void);
static void DashApp_Clear(void);

void DashApp_Init(void)
{
    DASHAPP_LOCK();
    appState = DASHAPP_INIT;
    waitForAck = 0u;
    retryCnt = 0u;
    initTimeout = 0u;
    DASHAPP_UNLOCK();
}

void DashApp_Cyclic(void *pvParameters)
{
    (void)pvParameters;
    DashApp_StateType state;
    uint8_t waiting;

    DASHAPP_LOCK();
    waiting = waitForAck;
    state = appState;
    DASHAPP_UNLOCK();

    if (0u == waiting)
    {
        if (0u != DASHAPP_GETIGNITION())
        {
            switch (state)
            {
                case DASHAPP_INIT:
                    if (initTimeout < DASHAPP_INIT_TICKS)
                    {
                        initTimeout++;
                    }
                    else
                    {
                        initTimeout = 0u;
                        DASHAPP_LOCK();
                        if (DASHAPP_INIT == appState)
                        {
                            appState = DASHAPP_PWRSTATE;
                        }
                        DASHAPP_UNLOCK();
                    }
                    break;
                case DASHAPP_PWRSTATE:
                    DashApp_SendPwrReport();
                    break;
                case DASHAPP_IDREQ:
                    DashApp_GetDashID();
                    break;
                case DASHAPP_PAGEREQ:
                    DashApp_ReqMfaPage(0u);
                    break;
                case DASHAPP_GETSTATUS:
                    DashApp_ReqArea(0u, 27u, 64u, 48u, 1u);
                    break;
                case DASHAPP_SEND2F:
                    DashApp_Send2FResp();
                    break;
                case DASHAPP_PREWRITE:
                    DashApp_InitDisplay();
                    break;
                case DASHAPP_WRITE:
                    DashApp_Write();
                    break;
                case DASHAPP_SHOW:
                    DashApp_Show(); // Show page
                    break;
                case DASHAPP_CLEAR:
                    DashApp_Clear(); // Delete page
                    break;
                default:
                    break;
            }
        }
        else
        {
            if (DASHAPP_INIT != state)
            {
                DASHAPP_DISCONNECT();
                DASHAPP_LOCK();
                appState = DASHAPP_INIT;
                waitForAck = 0u;
                initTimeout = 0u;
                DASHAPP_UNLOCK();
            }
        }
    }
}

DashApp_ReturnType DashApp_GetStatus(void)
{
    DashApp_ReturnType retVal = DASHAPP_ERR;
    DashApp_StateType state;
    DASHAPP_LOCK();
    state = appState;
    DASHAPP_UNLOCK();

    if (DASHAPP_READY == state)
    {
        retVal = DASHAPP_OK;
    }
    else if (DASHAPP_WRITE == state)
    {
        retVal = DASHAPP_BUSY;
    }
    else if (DASHAPP_SUSPEND == state)
    {
        retVal = DASHAPP_PAUSE;
    }
    else
    {
        /* Return not ok */
    }
    return retVal;
}

DashApp_ReturnType DashApp_Enter(void)
{
    DashApp_ReturnType retVal = DASHAPP_ERR;
    DASHAPP_LOCK();
    if (DASHAPP_SUSPEND == appState)
    {
        appState = DASHAPP_GETSTATUS;
        retVal = DASHAPP_OK;
    }
    DASHAPP_UNLOCK();
    return retVal;
}

DashApp_ReturnType DashApp_Exit(void)
{
    DashApp_ReturnType retVal = DASHAPP_ERR;
    DASHAPP_LOCK();
    if (DASHAPP_READY == appState)
    {
        appState = DASHAPP_CLEAR;
        retVal = DASHAPP_OK;
    }
    else if (DASHAPP_WRITE == appState)
    {
        retVal = DASHAPP_BUSY;
    }
    DASHAPP_UNLOCK();
    return retVal;
}

DashApp_ReturnType DashApp_Print(const DashApp_ContentType * const content)
{
    DashApp_ReturnType retVal = DASHAPP_ERR;
    uint8_t tmp;
    if ((NULL != content) && (content->len <= sizeof(dspContent.string)))
    {
        DASHAPP_LOCK();
        if (DASHAPP_READY == appState)
        {
            dspContent.ft = content->ft;
            dspContent.len = content->len;
            dspContent.mode = content->mode;
            dspContent.posX = content->posX;
            dspContent.posY = content->posY;
            for (tmp = 0u; tmp < dspContent.len; tmp++)
            {
                dspContent.string[tmp] = content->string[tmp];
            }

            if ((dspContent.mode == DASHAPP_ADD) || (dspContent.mode == DASHAPP_ADD_RAW))
            {
                appState = DASHAPP_WRITE;
            }
            else
            {
                appState = DASHAPP_PREWRITE;
            }
            retVal = DASHAPP_OK;
        }
        DASHAPP_UNLOCK();
    }
    return retVal;
}

DashApp_ReturnType DashApp_ClearScreen(void)
{
    DashApp_ReturnType retVal = DASHAPP_ERR;
    DASHAPP_LOCK();
    if (DASHAPP_READY == appState)
    {
        dspContent.len = 0u;
        appState = DASHAPP_PREWRITE;
        retVal = DASHAPP_OK;
    }
    DASHAPP_UNLOCK();
    return retVal;
}

void DashApp_TxConfirmation(uint8_t result)
{
    DASHAPP_LOCK();
    if (VWTP_OK == result)
    {
        waitForAck = 0u;
    }
    else if (VWTP_ERR == result)
    {
        appState = DASHAPP_INIT;
        waitForAck = 0u;
    }
    DASHAPP_UNLOCK();
}

void DashApp_Receive(uint8_t * dataPtr, uint16_t len)
{
    if ((NULL == dataPtr) || (0u == len))
    {
        return;
    }
    switch (dataPtr[0])
    {
        case DASHAPP_CMD_PWRSTATE:
            // request 0 from dash, response is 1
            if (len >= 2u)
            {
                DashApp_HandlePwrState(dataPtr[1]);
            }
            break;
        case DASHAPP_CMD_ID:
            // ID, response to 8
            DashApp_HandleDashID(&dataPtr[1]);
            break;
        case DASHAPP_CMD_PAGERESP:
            // response to 20
            DASHAPP_LOCK();
            appState = DASHAPP_GETSTATUS;
            DASHAPP_UNLOCK();
            break;
        case DASHAPP_CMD_2E_REQ:
            // request from dash, 2F is the response
            DASHAPP_LOCK();
            appState = DASHAPP_SEND2F;
            DASHAPP_UNLOCK();
            break;
        case DASHAPP_CMD_REQSTATUS:
            if (len >= 2u)
            {
                DashApp_HandleReqStatus(dataPtr[1]);
            }
            break;
        case DASHAPP_CMD_ERR:
            DASHAPP_DISCONNECT();
            DASHAPP_LOCK();
            appState = DASHAPP_INIT;
            waitForAck = 0u;
            DASHAPP_UNLOCK();
            break;
        default:
            break;
    }
}

static void DashApp_InitDisplay(void)
{
    if (VWTP_OK == DASHAPP_SENDTP((uint8_t *)DashApp_DspInit, sizeof(DashApp_DspInit)))
    {
        DASHAPP_LOCK();
        waitForAck = 1u;
        appState = DASHAPP_SHOW;
        DASHAPP_UNLOCK();
    }
}

static void DashApp_ReqArea(uint8_t startX, uint8_t startY, uint8_t endX, uint8_t endY, uint8_t response)
{
    uint8_t msg[7];
    msg[0] = DASHAPP_CMD_REQAREA;
    msg[1] = 0x05u; // length, 5 bytes
    msg[2] = 0x02u;
    if (0u != response)
    {
        msg[2] |= 0x80u; // response required
    }
    msg[3] = startX;
    msg[4] = startY;
    msg[5] = endX;
    msg[6] = endY;
    if (VWTP_OK == DASHAPP_SENDTP(msg, sizeof(msg)))
    {
        DASHAPP_LOCK();
        waitForAck = 1u;
        appState = DASHAPP_WAIT;
        DASHAPP_UNLOCK();
    }
}

static void DashApp_SendPwrReport(void)
{
    uint8_t msg[3];
    uint8_t ign;
    DASHAPP_LOCK();
    ign = ignitionState;
    DASHAPP_UNLOCK();

    msg[0] = DASHAPP_CMD_PWRREPORT;
    msg[1] = ign;
    msg[2] = 0u;
    if (VWTP_OK == DASHAPP_SENDTP(msg, sizeof(msg)))
    {
        DASHAPP_LOCK();
        waitForAck = 1u;
        if (DASHAPP_KEY_OFF != ign)
        {
            appState = DASHAPP_IDREQ;
        }
        DASHAPP_UNLOCK();
    }
    else
    {
        if (retryCnt > 3u)
        {
            DASHAPP_LOCK();
            appState = DASHAPP_INIT;
            DASHAPP_UNLOCK();
            retryCnt = 0u;
        }
        else
        {
            retryCnt++;
        }
    }
}

static void DashApp_ReqMfaPage(uint8_t pageId)
{
    uint8_t msg[4];
    msg[0] = DASHAPP_CMD_PAGEREQ;
    msg[1] = 0x3Bu;
    msg[2] = 0xA0u;
    msg[3] = pageId;
    if (VWTP_OK == DASHAPP_SENDTP(msg, sizeof(msg)))
    {
        DASHAPP_LOCK();
        waitForAck = 1u;
        appState = DASHAPP_WAIT;
        DASHAPP_UNLOCK();
    }
}

static void DashApp_GetDashID(void)
{
    uint8_t msg[1];
    msg[0] = DASHAPP_CMD_IDREQ;
    if (VWTP_OK == DASHAPP_SENDTP(msg, sizeof(msg)))
    {
        DASHAPP_LOCK();
        waitForAck = 1u;
        appState = DASHAPP_WAIT;
        DASHAPP_UNLOCK();
    }
}

static void DashApp_Send2FResp(void)
{
    uint8_t msg[1];
    msg[0] = DASHAPP_CMD_2F_RESP;
    if (VWTP_OK == DASHAPP_SENDTP(msg, sizeof(msg)))
    {
        DASHAPP_LOCK();
        waitForAck = 1u;
        appState = DASHAPP_GETSTATUS;
        DASHAPP_UNLOCK();
    }
}

static void DashApp_Write(void)
{
    uint8_t msg[sizeof(dspContent.string) + 5u];
    uint8_t contentLen;
    uint8_t i = 0u;

    DASHAPP_LOCK();
    contentLen = dspContent.len;
    if (contentLen > sizeof(dspContent.string))
    {
        contentLen = sizeof(dspContent.string);
    }
    if (0u < contentLen)
    {
        msg[0] = DASHAPP_CMD_WRITE;
        msg[1] = (uint8_t)(contentLen + 3u); // string length + 3
        msg[2] = (uint8_t)dspContent.ft;     // params: font
        msg[3] = dspContent.posX;
        msg[4] = dspContent.posY;
        for (i = 0u; i < contentLen; i++)
        {
            if (DASHAPP_ADD_RAW == dspContent.mode)
            {
                msg[5u + i] = (uint8_t)dspContent.string[i];
            }
            else
            {
                msg[5u + i] = (uint8_t)DashApp_FixASCII(dspContent.string[i]);
            }
        }
    }
    DASHAPP_UNLOCK();

    if (0u < contentLen)
    {
        if (VWTP_OK == DASHAPP_SENDTP(msg, (uint16_t)(contentLen + 5u)))
        {
            DASHAPP_LOCK();
            waitForAck = 1u;
            appState = DASHAPP_READY;
            DASHAPP_UNLOCK();
        }
    }
    else
    {
        DASHAPP_LOCK();
        appState = DASHAPP_READY;
        DASHAPP_UNLOCK();
    }
}

static void DashApp_Show(void)
{
    uint8_t msg[1];
    msg[0] = DASHAPP_CMD_SHOW;
    if (VWTP_OK == DASHAPP_SENDTP(msg, sizeof(msg)))
    {
        DASHAPP_LOCK();
        waitForAck = 1u;
        appState = DASHAPP_READY;
        DASHAPP_UNLOCK();
    }
}

static void DashApp_Clear(void)
{
    uint8_t msg[1];
    msg[0] = DASHAPP_CMD_CLEAR;
    if (VWTP_OK == DASHAPP_SENDTP(msg, sizeof(msg)))
    {
        DASHAPP_LOCK();
        waitForAck = 1u;
        appState = DASHAPP_SUSPEND;
        DASHAPP_UNLOCK();
    }
}

static void DashApp_HandlePwrState(uint8_t val)
{
    DASHAPP_LOCK();
    ignitionState = val;
    appState = DASHAPP_PWRSTATE;
    DASHAPP_UNLOCK();
}

static void DashApp_HandleReqStatus(uint8_t val)
{
    if (0xC0u == val)
    {
        // Request rejected, parameter error
        DASHAPP_DISCONNECT();
        DASHAPP_LOCK();
        appState = DASHAPP_INIT;
        waitForAck = 0u;
        DASHAPP_UNLOCK();
    }
    else if (0x05u == val)
    {
        // Request OK, pending, wait for 2E
        DASHAPP_LOCK();
        appState = DASHAPP_WAIT;
        DASHAPP_UNLOCK();
    }
    else if ((0x04u == val) || (0x84u == val))
    {
        // Request OK, busy, wait for 85
        DASHAPP_LOCK();
        appState = DASHAPP_SUSPEND;
        DASHAPP_UNLOCK();
    }
    else if (0x85u == val)
    {
        // Data transfer
        DASHAPP_LOCK();
        appState = DASHAPP_PREWRITE;
        DASHAPP_UNLOCK();
    }
    else
    {
        // Unknown status
    }
}

static void DashApp_HandleDashID(uint8_t * data)
{
    (void)data;
    DASHAPP_LOCK();
    appState = DASHAPP_PAGEREQ;
    DASHAPP_UNLOCK();
}

static char DashApp_FixASCII(char c)
{
    char retVal;
    switch (c)
    {
        case 'a':
        case 'b':
        case 'c':
        case 'd':
        case 'e':
        case 'f':
        case 'g':
        case 'h':
        case 'i':
        case 'j':
        case 'k':
        case 'l':
        case 'm':
        case 'n':
        case 'o':
        case 'p':
            retVal = (char)(c - (char)96);
            break;
        case ' ':
            retVal = (char)0x65;
            break;
        default:
            retVal = c;
            break;
    }
    return retVal;
}
