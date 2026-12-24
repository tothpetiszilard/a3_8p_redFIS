#include "dis.h"
#include "dis_cfg.h"
#include "dis_enablers.h"
#include "stalkButtons.h"

typedef enum
{
    DIS_TASK_LABELS,
    DIS_TASK_VALUES,
} DisDspTaskType;

#define DIS_PAGE_NONE (0xFFu)

static uint8_t actualPage = 0u;
static uint8_t actualRow = 0u;
static DisDspTaskType dspTask = DIS_TASK_LABELS;
static DashApp_ContentType dspBuffer;
static uint8_t diagBuffer[3u];
#if (0 != DIS_CFG_NAV_ROUTING)
static uint8_t wasRoutingActive = 0u;
static uint8_t isRoutingActive = 0u;
#endif
#if (1 == DIS_CFG_RESET_EXIT_ENTER)
static uint8_t exited = 0u;
#endif

static void Dis_CreateStrings(DashApp_ContentType * out, const DashApp_ContentType * const row, uint8_t * data);
static void Dis_HandleDisplay(void);
static Diag_ReturnType Dis_GetDiagData(const DisDiagRefType * const ref);
static bool Dis_PageEnabled(const uint8_t pageIdx);
static void Dis_Navigate(const int8_t direction);
static void Dis_RecoverPage(void);
static uint8_t Dis_StepPage(const uint8_t page, const int8_t direction, const uint8_t total);
static uint8_t Dis_TotalPages(void);

void Dis_Init(void)
{
    actualPage = 0u;
    actualRow = 0u;
    dspTask = DIS_TASK_LABELS;
    #if (0 != DIS_CFG_NAV_ROUTING)
    wasRoutingActive = 0u;
    isRoutingActive = 0u;
    #endif
    #if (1 == DIS_CFG_RESET_EXIT_ENTER)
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
    const StalkButtons_Type buttons = StalkButtons_Get();

    if (DASHAPP_ERR != dashStatus)
    {
        if (STALKBUTTONS_UP == buttons)
        {
            Dis_Navigate(1);
        }
        else if (STALKBUTTONS_DOWN == buttons)
        {
            Dis_Navigate(-1);
        }
        #if (1 == DIS_CFG_RESET_EXIT_ENTER)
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
        #if (0 != DIS_CFG_NAV_ROUTING)
        // Dashboard is not available, report it to Nav also
        (void)NavApp_Pause();
        #endif //DIS_CFG_NAV_ROUTING
    }
}

void Dis_StepDisplay(void)
{
    const DashApp_ReturnType dashStatus = DashApp_GetStatus();

    if (DASHAPP_OK == dashStatus)
    {
        #if (0 != DIS_CFG_NAV_ROUTING)
        if (actualPage < DIS_CFG_PAGE_COUNT)
        {
            isRoutingActive = 0u;
            if (wasRoutingActive != isRoutingActive)
            {
                if (NAVAPP_OK == NavApp_Pause())
                {
                    (void)DashApp_ClearScreen();
                    wasRoutingActive = isRoutingActive;
                }
            }
            else if (Dis_PageEnabled(actualPage))
            {
                Dis_HandleDisplay();
            }
            else
            {
                /* The selected page got disabled by its enabler */
                Dis_RecoverPage();
            }
        }
        #endif //DIS_CFG_NAV_ROUTING
        #if (1 == DIS_CFG_NAV_ROUTING)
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
        #else
        if (Dis_PageEnabled(actualPage))
        {
            Dis_HandleDisplay();
        }
        else
        {
            /* The selected page got disabled by its enabler */
            Dis_RecoverPage();
        }
        #endif //DIS_CFG_NAV_ROUTING
    }
    #if (0 != DIS_CFG_NAV_ROUTING)
    else if ((DASHAPP_PAUSE == dashStatus) && (0u != isRoutingActive))
    {
        if (NAVAPP_OK == NavApp_Pause())
        {
            isRoutingActive = 0u;
            wasRoutingActive = isRoutingActive;
        }
    }
    #endif //DIS_CFG_NAV_ROUTING
}

void Dis_Cyclic(void *pvParameters)
{
    (void)pvParameters;
    Dis_HandleInput();
    Dis_StepDisplay();
}

static uint8_t Dis_TotalPages(void)
{
    #if (0 != DIS_CFG_NAV_ROUTING)
    /* The routing page is the last virtual page */
    return (uint8_t)(DIS_CFG_PAGE_COUNT + 1u);
    #else
    return DIS_CFG_PAGE_COUNT;
    #endif
}

static bool Dis_PageEnabled(const uint8_t pageIdx)
{
    bool enabled = true;

    if (pageIdx < DIS_CFG_PAGE_COUNT)
    {
        const DisEnablerFnType enable = DIS_CFG_PAGE_TABLE[pageIdx].enable;
        enabled = (NULL == enable) ? true : enable();
    }
    /* The routing page (last virtual page) is always enabled */

    return enabled;
}

static uint8_t Dis_StepPage(const uint8_t page, const int8_t direction, const uint8_t total)
{
    int stepped = (int)page + direction;
    #if (0 != DIS_CFG_NAV_WRAP)
    stepped = ((stepped % (int)total) + (int)total) % (int)total;
    #endif

    return ((stepped >= 0) && (stepped < (int)total)) ? (uint8_t)stepped : DIS_PAGE_NONE;
}

static void Dis_Navigate(const int8_t direction)
{
    const uint8_t total = Dis_TotalPages();
    uint8_t page = actualPage;
    bool found = false;
    uint8_t scanned = 0u;

    while ((scanned < total) && (!found))
    {
        scanned++;
        const uint8_t next = Dis_StepPage(page, direction, total);
        if (DIS_PAGE_NONE == next)
        {
            break;
        }
        page = next;
        found = Dis_PageEnabled(page);
    }

    if (found)
    {
        actualPage = page;
        actualRow = 0u;
    }
}

static void Dis_RecoverPage(void)
{
    const uint8_t total = Dis_TotalPages();
    uint8_t page = actualPage;
    bool found = false;
    uint8_t scanned = 0u;

    while ((scanned < total) && (!found))
    {
        scanned++;
        page = Dis_StepPage(page, 1, total);
        if (DIS_PAGE_NONE == page)
        {
            page = 0u;
        }
        found = Dis_PageEnabled(page);
    }

    if (found)
    {
        actualPage = page;
        actualRow = 0u;
    }
}

static void Dis_HandleDisplay(void)
{
    const DashApp_ReturnType status = DashApp_GetStatus();
    const DisPageType * const pagePtr = &DIS_CFG_PAGE_TABLE[actualPage];

    if (DASHAPP_OK == status)
    {
        /* Display is ready */
        switch (dspTask)
        {
            case DIS_TASK_LABELS:
                if (actualRow < pagePtr->rowCount)
                {
                    // Send constant labels
                    if (DASHAPP_OK == DashApp_Print(&pagePtr->rows[actualRow].label))
                    {
                        actualRow++;
                    }
                }
                else
                {
                    actualRow = 0u;
                    dspTask = DIS_TASK_VALUES;
                }
                break;
            case DIS_TASK_VALUES:
                if (actualRow < pagePtr->rowCount)
                {
                    // Create strings from diag data
                    if (DIAG_OK == Dis_GetDiagData(&pagePtr->rows[actualRow].diag))
                    {
                        Dis_CreateStrings(&dspBuffer, &pagePtr->rows[actualRow].value, diagBuffer);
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
                    dspTask = DIS_TASK_LABELS;
                }
                break;
            default:
                break;
        }
    }
    else if (DASHAPP_ERR == status)
    {
        dspTask = DIS_TASK_LABELS;
        actualRow = 0u;
        /* Display is not available */
    }
    else
    {
        /* A command is in progress */
    }
}

static Diag_ReturnType Dis_GetDiagData(const DisDiagRefType * const ref)
{
    Diag_ReturnType result;

    if (DIS_DIAG_SRC_DASHDIAG == ref->src)
    {
        result = DashDiag_GetChData((DashDiag_ChannelIdType)ref->ch, diagBuffer, ref->timeout);
    }
    else
    {
        result = EngineDiag_GetChData((EngineDiag_ChannelIdType)ref->ch, diagBuffer, ref->timeout);
    }

    return result;
}

static void Dis_CreateStrings(DashApp_ContentType * out, const DashApp_ContentType * const row, uint8_t * data)
{
    out->ft = row->ft;
    out->posX = row->posX;
    out->posY = row->posY;
    out->mode = row->mode;
    out->len = Dis_DecodeFrame(out->string, data);
}