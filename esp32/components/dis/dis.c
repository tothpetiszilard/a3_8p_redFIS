#include "dis.h"
#include "dis_cfg.h"
#include "kwp.h"
#include "kwp_cfg.h"
#include "string.h"
#include "stalkButtons.h"

typedef enum
{
    DIS_PROCESS,
    DIS_DISPLAY_C,
    DIS_DISPLAY_V,
} DisDspTaskType;

static const DisPageType pages[1] =
{
    {
        .labelCnt = 3,
        .labels = pageLabels[0],
        .dataCnt = 3,
        .data = pageData[0],
        .diagCnt = 3,
        .diagChs = pageDiag[0],
    }
};

static void Dis_CreateStrings(DashApp_ContentType * out, const DashApp_ContentType * const row, uint8_t * data);
static void HandleDisplay(const DisPageType * pagePtr);

static StalkButtons_Type buttons = STALKBUTTONS_NOEVENT;
static uint8_t actualPage = 0u;
static uint8_t actualRow = 0u;
static DashApp_ContentType dspBuffer;
static uint8_t diagBuffer[3u];
#if (0 != CONFIG_DIS_NAV_ROUTING)
static uint8_t wasRoutingActive = 0u;
static uint8_t isRoutingActive = 0u;
#endif
#if (1 == CONFIG_DIS_STALKBUTTON_RESET_EXIT_ENTER)
static uint8_t exited = 0u;
#endif

void Dis_Init(void)
{
    actualPage = 0u;
    actualRow = 0u;
    #if (0 != CONFIG_DIS_NAV_ROUTING)
    wasRoutingActive = 0u;
    isRoutingActive = 0u;
    #endif
    #if (1 == CONFIG_DIS_STALKBUTTON_RESET_EXIT_ENTER)
    exited = 0u;
    #endif
    #if (1 == CONFIG_BENCH_TEST_MODE)
    DashDiag_Init();
    #else
    EngineDiag_Init();
    #endif
}

void Dis_HandleInput(void)
{
    const DashApp_ReturnType dashStatus = DashApp_GetStatus();
    buttons = StalkButtons_Get();

    if (DASHAPP_ERR != dashStatus)
    {
        #if (0 != CONFIG_DIS_NAV_ROUTING)
        if ((STALKBUTTONS_UP == buttons) && ((1u + (sizeof(pages) / sizeof(pages[0]))) > actualPage))
        #else
        if ((STALKBUTTONS_UP == buttons) && ((sizeof(pages) / sizeof(pages[0])) > actualPage))
        #endif //CONFIG_DIS_NAV_ROUTING
        {
            actualPage++;
            actualRow = 0u;
        }
        else if ((STALKBUTTONS_DOWN == buttons) && (0u < actualPage))
        {
            actualPage--;
            actualRow = 0u;
        }
        #if (1 == CONFIG_DIS_STALKBUTTON_RESET_EXIT_ENTER)
        else if (STALKBUTTONS_RESET == buttons)
        {
            if (0u == exited)
            {
                if (DASHAPP_OK == DashApp_Exit())
                {
                    exited = 1u;
                    actualRow = 0u;
                }
            }
            else
            {
                if (DASHAPP_OK == DashApp_Enter())
                {
                    exited = 0u;
                }
            }
        }
        #endif
        else
        {
            // Don't change the page
        }
    }
    else
    {
        #if (0 != CONFIG_DIS_NAV_ROUTING)
        // Dashboard is not available, report it to Nav also
        (void)NavApp_Pause();
        #endif //CONFIG_DIS_NAV_ROUTING
    }
}

void Dis_StepDisplay(void)
{
    const DisPageType * pagePtr = NULL;
    const DashApp_ReturnType dashStatus = DashApp_GetStatus();

    if (DASHAPP_OK == dashStatus)
    {
        if (actualPage < (sizeof(pages) / sizeof(pages[0])))
        {
            #if (0 != CONFIG_DIS_NAV_ROUTING)
            isRoutingActive = 0u;
            if (wasRoutingActive != isRoutingActive)
            {
                if (NAVAPP_OK == NavApp_Pause())
                {
                    (void)DashApp_ClearScreen();
                    wasRoutingActive = isRoutingActive;
                }
            }
            else
            #endif //CONFIG_DIS_NAV_ROUTING
            {
                pagePtr = &pages[actualPage];
                HandleDisplay(pagePtr);
            }
        }
        #if (0 != CONFIG_DIS_NAV_ROUTING)
        else if (0u == isRoutingActive) // routing is not active but it should be
        {
            if (DASHAPP_OK == DashApp_ClearScreen())
            {
                isRoutingActive = 1u;
            }
        }
        else if (wasRoutingActive != isRoutingActive)
        {
            // routing is active but not yet displayed
            (void)NavApp_Continue();
            wasRoutingActive = isRoutingActive;
        }
        else
        {
            // Nothing to do here
        }
        #endif //CONFIG_DIS_NAV_ROUTING
    }
    #if (0 != CONFIG_DIS_NAV_ROUTING)
    else if ((DASHAPP_PAUSE == dashStatus) && (0u != isRoutingActive))
    {
        if (NAVAPP_OK == NavApp_Pause())
        {
            isRoutingActive = 0u;
            wasRoutingActive = isRoutingActive;
        }
    }
    #endif //CONFIG_DIS_NAV_ROUTING
}

void Dis_Cyclic(void *pvParameters)
{
    (void)pvParameters;
    Dis_HandleInput();
    Dis_StepDisplay();
}

static void HandleDisplay(const DisPageType * pagePtr)
{
    static DisDspTaskType dspTask = DIS_DISPLAY_C;
    const DashApp_ReturnType status = DashApp_GetStatus();
    if (DASHAPP_OK == status)
    {
        /* Display is ready */
        switch (dspTask)
        {
            case DIS_DISPLAY_C:
                if (actualRow < pagePtr->labelCnt)
                {
                    // Send constant labels
                    if (DASHAPP_OK == DashApp_Print((DashApp_ContentType *)&pagePtr->labels[actualRow]))
                    {
                        actualRow++;
                    }
                }
                else
                {
                    actualRow = 0u;
                    dspTask = DIS_DISPLAY_V;
                }
                break;
            case DIS_DISPLAY_V:
                if (actualRow < pagePtr->dataCnt)
                {
                    // Create strings from KWP data
                    #if (1 == CONFIG_BENCH_TEST_MODE)
                    if (DIAG_OK == DashDiag_GetChData(pagePtr->diagChs[actualRow].diagCh, diagBuffer, pagePtr->diagChs[actualRow].timeout))
                    #else
                    if (DIAG_OK == EngineDiag_GetChData(pagePtr->diagChs[actualRow].diagCh, diagBuffer, pagePtr->diagChs[actualRow].timeout))
                    #endif
                    {
                        Dis_CreateStrings(&dspBuffer, &pages[actualPage].data[actualRow], diagBuffer);
                        // Send values
                        if (DASHAPP_OK == DashApp_Print(&dspBuffer))
                        {
                            actualRow++;
                        }
                    }
                }
                else
                {
                    actualRow = 0u;
                    dspTask = DIS_DISPLAY_C;
                }
                break;
            default:
                break;
        }
    }
    else if (DASHAPP_ERR == status)
    {
        dspTask = DIS_DISPLAY_C;
        actualRow = 0u;
        /* Display is not available */
    }
    else
    {
        /* A command is in progress */
    }
}

static void Dis_CreateStrings(DashApp_ContentType * out, const DashApp_ContentType * const row, uint8_t * data)
{
    out->ft = row->ft;
    out->posX = row->posX;
    out->posY = row->posY;
    out->mode = row->mode;
    out->len = Dis_DecodeFrame(out->string, data);
}
