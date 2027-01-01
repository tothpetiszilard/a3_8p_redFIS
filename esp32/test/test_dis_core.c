/* Unit tests of the redesigned dis core.
 *
 * The test translation unit includes dis.c (and the real dis_decode.c) and
 * overrides the compile-time hooks:
 *   DIS_CFG_PAGE_TABLE -> a test page table with one enabler-gated page
 * Dependency headers are mocked with CMock:
 *   dashapp, stalkButtons, navapp, enginediag, dashdiag
 * Compile-time options come from sdkconfig (build/config):
 *   CONFIG_DIS_NAV_ROUTING=y, CONFIG_BENCH_TEST_MODE=y,
 *   wrap and RESET/EXIT handling are off here (see test_dis_core_opts.c).
 */

#include "unity.h"
#include <stdbool.h>
#include <string.h>

#include "mock_dashapp.h"
#include "mock_stalkButtons.h"
#include "mock_navapp.h"
#include "mock_enginediag.h"
#include "mock_dashdiag.h"

#define DIS_CFG_BT_AUDIO_PAGE (0)
#define DIS_CFG_NAV_ROUTING_ENABLER NULL
#define DIS_CFG_PAGE_TABLE disTestPages

#include "dis_cfg.h"

/* ------------------------------------------------------------------ */
/* Test page table                                                     */
/* ------------------------------------------------------------------ */

static bool specialEnabled = true;

static bool DisEnabler_Special(void)
{
    return specialEnabled;
}

static const DisRowType disTestRows0[] =
{
    {
        .label = {
            .mode = DASHAPP_ADD, .posX = 1u, .posY = 11u,
            .string = "A0", .len = 2u, .ft = DASHAPP_FONT_S,
        },
        .value = {
            .mode = DASHAPP_ADD, .posX = 24u, .posY = 11u,
            .string = "", .len = 4u, .ft = DASHAPP_FONT_L,
        },
        .diag = {
            .src = DIS_DIAG_SRC_DASHDIAG, .ch = DASHDIAG_CH_VEHICLESPEED, .timeout = 2000u,
        },
    },
    {
        .label = {
            .mode = DASHAPP_ADD, .posX = 1u, .posY = 21u,
            .string = "A1", .len = 2u, .ft = DASHAPP_FONT_S,
        },
        .value = {
            .mode = DASHAPP_ADD, .posX = 24u, .posY = 21u,
            .string = "", .len = 4u, .ft = DASHAPP_FONT_L,
        },
        .diag = {
            .src = DIS_DIAG_SRC_DASHDIAG, .ch = DASHDIAG_CH_OILPRESSURE, .timeout = 10000u,
        },
    },
};

static const DisRowType disTestRows1[] =
{
    {
        .label = {
            .mode = DASHAPP_ADD, .posX = 1u, .posY = 11u,
            .string = "B0", .len = 2u, .ft = DASHAPP_FONT_S,
        },
        .value = {
            .mode = DASHAPP_ADD, .posX = 24u, .posY = 11u,
            .string = "", .len = 4u, .ft = DASHAPP_FONT_L,
        },
        .diag = {
            .src = DIS_DIAG_SRC_ENGINEDIAG, .ch = ENGINEDIAG_CH_IATTEMP7, .timeout = 1234u,
        },
    },
};

static const DisRowType disTestRows2[] =
{
    {
        .label = {
            .mode = DASHAPP_ADD, .posX = 1u, .posY = 11u,
            .string = "G0", .len = 2u, .ft = DASHAPP_FONT_S,
        },
        .value = {
            .mode = DASHAPP_ADD, .posX = 24u, .posY = 11u,
            .string = "", .len = 4u, .ft = DASHAPP_FONT_L,
        },
        .diag = {
            .src = DIS_DIAG_SRC_DASHDIAG, .ch = DASHDIAG_CH_FUELLEVEL1, .timeout = 6000u,
        },
    },
};

static const DisPageType disTestPages[] =
{
    { .name = "Alpha", .enable = NULL,                   .rowCount = 2u, .rows = disTestRows0 },
    { .name = "Beta",  .enable = DisEnabler_Special,      .rowCount = 1u, .rows = disTestRows1 },
    { .name = "Gamma", .enable = NULL,                   .rowCount = 1u, .rows = disTestRows2 },
};

#include "dis.c"
#include "dis_decode.c"

/* ------------------------------------------------------------------ */
/* Mock callbacks (registered with X_Stub in setup)                   */
/* ------------------------------------------------------------------ */

static DashApp_ReturnType dashStatus;
static NavApp_ReturnType navPauseStatus;
static NavApp_ReturnType navContinueStatus;
static StalkButtons_Type buttons;
static Diag_ReturnType diagStatus;

static DashApp_ContentType lastPrint;
static uint32_t printCnt;
static bool printBusy;

static DashDiag_ChannelIdType lastDashCh;
static uint32_t lastDashTimeout;
static EngineDiag_ChannelIdType lastEngineCh;
static uint32_t lastEngineTimeout;
static uint8_t diagData[3u];

static int dashDiagInitCnt;
static int engineDiagInitCnt;
static int navPauseCnt;
static int navContinueCnt;

static DashApp_ReturnType DashApp_GetStatus_Callback(int cmock_num_calls)
{
    (void)cmock_num_calls;
    return dashStatus;
}

static NavApp_ReturnType NavApp_Pause_Callback(int cmock_num_calls)
{
    (void)cmock_num_calls;
    navPauseCnt++;
    return navPauseStatus;
}

static NavApp_ReturnType NavApp_Continue_Callback(int cmock_num_calls)
{
    (void)cmock_num_calls;
    navContinueCnt++;
    return navContinueStatus;
}

static StalkButtons_Type StalkButtons_Get_Callback(int cmock_num_calls)
{
    (void)cmock_num_calls;
    return buttons;
}

static DashApp_ReturnType DashApp_Print_Callback(const DashApp_ContentType *const content, int cmock_num_calls)
{
    (void)cmock_num_calls;
    if (printBusy)
    {
        return DASHAPP_BUSY;
    }
    lastPrint = *content;
    printCnt++;
    return DASHAPP_OK;
}

static DashApp_ReturnType DashApp_ClearScreen_Callback(int cmock_num_calls)
{
    (void)cmock_num_calls;
    return DASHAPP_OK;
}

static DashApp_ReturnType DashApp_Enter_Callback(int cmock_num_calls)
{
    (void)cmock_num_calls;
    return DASHAPP_OK;
}

static DashApp_ReturnType DashApp_Exit_Callback(int cmock_num_calls)
{
    (void)cmock_num_calls;
    return DASHAPP_OK;
}

static Diag_ReturnType DashDiag_Init_Callback(int cmock_num_calls)
{
    (void)cmock_num_calls;
    dashDiagInitCnt++;
    return DIAG_OK;
}

static Diag_ReturnType DashDiag_GetChData_Callback(const DashDiag_ChannelIdType ch, uint8_t * dataPtr, uint32_t timeout, int cmock_num_calls)
{
    (void)cmock_num_calls;
    lastDashCh = ch;
    lastDashTimeout = timeout;
    memcpy(dataPtr, diagData, 3u);
    return diagStatus;
}

static Diag_ReturnType EngineDiag_GetChData_Callback(const EngineDiag_ChannelIdType ch, uint8_t * dataPtr, uint32_t timeout, int cmock_num_calls)
{
    (void)cmock_num_calls;
    lastEngineCh = ch;
    lastEngineTimeout = timeout;
    memcpy(dataPtr, diagData, 3u);
    return diagStatus;
}

void setUp(void)
{
    dashStatus = DASHAPP_OK;
    navPauseStatus = NAVAPP_OK;
    navContinueStatus = NAVAPP_OK;
    buttons = STALKBUTTONS_NOEVENT;
    diagStatus = DIAG_OK;
    diagData[0] = 7u;
    diagData[1] = 250u;
    diagData[2] = 5u;

    specialEnabled = true;
    printCnt = 0u;
    printBusy = false;
    memset(&lastPrint, 0, sizeof(lastPrint));

    lastDashCh = DASHDIAG_CH_MAX;
    lastDashTimeout = 0u;
    lastEngineCh = ENGINEDIAG_CH_MAX;
    lastEngineTimeout = 0u;
    dashDiagInitCnt = 0;
    engineDiagInitCnt = 0;
    navPauseCnt = 0;
    navContinueCnt = 0;

    actualPage = 0u;
    actualRow = 0u;
    dspTask = DIS_TASK_LABELS;
    #if (0 != DIS_CFG_NAV_ROUTING)
    wasRoutingActive = 0u;
    isRoutingActive = 0u;
    #endif

    DashApp_GetStatus_Stub(DashApp_GetStatus_Callback);
    NavApp_Pause_Stub(NavApp_Pause_Callback);
    NavApp_Continue_Stub(NavApp_Continue_Callback);
    StalkButtons_Get_Stub(StalkButtons_Get_Callback);
    DashApp_Print_Stub(DashApp_Print_Callback);
    DashApp_ClearScreen_Stub(DashApp_ClearScreen_Callback);
    DashApp_Enter_Stub(DashApp_Enter_Callback);
    DashApp_Exit_Stub(DashApp_Exit_Callback);
    DashDiag_Init_Stub(DashDiag_Init_Callback);
    DashDiag_GetChData_Stub(DashDiag_GetChData_Callback);
    EngineDiag_GetChData_Stub(EngineDiag_GetChData_Callback);
}

void tearDown(void)
{
}

/* ------------------------------------------------------------------ */
/* Tests                                                               */
/* ------------------------------------------------------------------ */

void test_Init_ResetsPageAndRow(void)
{
    actualPage = 2u;
    actualRow = 1u;
    wasRoutingActive = 1u;
    isRoutingActive = 1u;

    Dis_Init();

    TEST_ASSERT_EQUAL_UINT8(0u, actualPage);
    TEST_ASSERT_EQUAL_UINT8(0u, actualRow);
    TEST_ASSERT_EQUAL_UINT8(0u, wasRoutingActive);
    TEST_ASSERT_EQUAL_UINT8(0u, isRoutingActive);
}

void test_Init_BenchModeCallsDashDiagInit(void)
{
    Dis_Init();
    TEST_ASSERT_EQUAL(1, dashDiagInitCnt);
    TEST_ASSERT_EQUAL(0, engineDiagInitCnt);
}

void test_HandleInput_UpAdvancesPage(void)
{
    buttons = STALKBUTTONS_UP;
    Dis_HandleInput();
    TEST_ASSERT_EQUAL_UINT8(1u, actualPage);
    TEST_ASSERT_EQUAL_UINT8(0u, actualRow);
}

void test_HandleInput_UpWalksToRoutingPage(void)
{
    buttons = STALKBUTTONS_UP;
    actualPage = 2u;
    Dis_HandleInput();
    TEST_ASSERT_EQUAL_UINT8(3u, actualPage);
}

void test_HandleInput_UpAtRoutingPageStays(void)
{
    buttons = STALKBUTTONS_UP;
    actualPage = 3u;
    Dis_HandleInput();
    TEST_ASSERT_EQUAL_UINT8(3u, actualPage);
}

void test_HandleInput_DownAtFirstPageStays(void)
{
    buttons = STALKBUTTONS_DOWN;
    actualPage = 0u;
    Dis_HandleInput();
    TEST_ASSERT_EQUAL_UINT8(0u, actualPage);
}

void test_HandleInput_DownFromRoutingPage(void)
{
    buttons = STALKBUTTONS_DOWN;
    actualPage = 3u;
    Dis_HandleInput();
    TEST_ASSERT_EQUAL_UINT8(2u, actualPage);
}

void test_HandleInput_SkipsDisabledPageUp(void)
{
    specialEnabled = false;
    buttons = STALKBUTTONS_UP;
    Dis_HandleInput();
    TEST_ASSERT_EQUAL_UINT8(2u, actualPage);
}

void test_HandleInput_SkipsDisabledPageDown(void)
{
    specialEnabled = false;
    buttons = STALKBUTTONS_DOWN;
    actualPage = 2u;
    Dis_HandleInput();
    TEST_ASSERT_EQUAL_UINT8(0u, actualPage);
}

void test_HandleInput_DashErrPausesNav(void)
{
    dashStatus = DASHAPP_ERR;
    buttons = STALKBUTTONS_NOEVENT;
    Dis_HandleInput();
    TEST_ASSERT_EQUAL(1, navPauseCnt);
    /* NavApp_Pause was invoked; no page change happened */
    TEST_ASSERT_EQUAL_UINT8(0u, actualPage);
}

void test_HandleInput_NoButtonKeepsPage(void)
{
    buttons = STALKBUTTONS_NOEVENT;
    actualPage = 1u;
    Dis_HandleInput();
    TEST_ASSERT_EQUAL_UINT8(1u, actualPage);
}

void test_StepDisplay_LabelsThenValues(void)
{
    /* Page 0 has 2 rows: A0, A1 */
    Dis_StepDisplay();
    TEST_ASSERT_EQUAL_UINT8(1u, printCnt);
    TEST_ASSERT_EQUAL_STRING("A0", lastPrint.string);

    Dis_StepDisplay();
    TEST_ASSERT_EQUAL_UINT8(2u, printCnt);
    TEST_ASSERT_EQUAL_STRING("A1", lastPrint.string);

    /* Phase switch: labels done, no print on the switching step */
    Dis_StepDisplay();
    TEST_ASSERT_EQUAL_UINT8(2u, printCnt);

    /* Values phase: row 0 value from VEHICLESPEED frame {7,250,5} -> "12" */
    Dis_StepDisplay();
    TEST_ASSERT_EQUAL_UINT8(3u, printCnt);
    TEST_ASSERT_EQUAL_STRING("12", lastPrint.string);
    TEST_ASSERT_EQUAL_UINT8(2u, lastPrint.len);
    TEST_ASSERT_EQUAL(DASHDIAG_CH_VEHICLESPEED, lastDashCh);
    TEST_ASSERT_EQUAL_UINT32(2000u, lastDashTimeout);

    /* Row 1 from OILPRESSURE, frame {7,100,2} -> "2" */
    diagData[1] = 100u;
    diagData[2] = 2u;
    Dis_StepDisplay();
    TEST_ASSERT_EQUAL_UINT8(4u, printCnt);
    TEST_ASSERT_EQUAL_STRING("2", lastPrint.string);
    TEST_ASSERT_EQUAL(DASHDIAG_CH_OILPRESSURE, lastDashCh);
    TEST_ASSERT_EQUAL_UINT32(10000u, lastDashTimeout);

    /* Phase switch back, then labels again */
    Dis_StepDisplay();
    TEST_ASSERT_EQUAL_UINT8(4u, printCnt);

    Dis_StepDisplay();
    TEST_ASSERT_EQUAL_UINT8(5u, printCnt);
    TEST_ASSERT_EQUAL_STRING("A0", lastPrint.string);
}

void test_StepDisplay_ValueUsesEngineDiagSource(void)
{
    actualPage = 1u; /* Beta: enginediag IATTEMP7, frame {1,10,5} -> "10" */
    diagData[0] = 1u;
    diagData[1] = 10u;
    diagData[2] = 5u;

    Dis_StepDisplay(); /* label B0 */
    TEST_ASSERT_EQUAL_STRING("B0", lastPrint.string);

    Dis_StepDisplay(); /* phase switch: no print */
    TEST_ASSERT_EQUAL_STRING("B0", lastPrint.string);

    Dis_StepDisplay(); /* value */
    TEST_ASSERT_EQUAL_STRING("10", lastPrint.string);
    TEST_ASSERT_EQUAL(ENGINEDIAG_CH_IATTEMP7, lastEngineCh);
    TEST_ASSERT_EQUAL_UINT32(1234u, lastEngineTimeout);
}

void test_StepDisplay_DiagFailHoldsRow(void)
{
    diagStatus = DIAG_ERR;
    Dis_StepDisplay(); /* label A0 */
    Dis_StepDisplay(); /* label A1 */
    TEST_ASSERT_EQUAL_UINT8(2u, printCnt);

    Dis_StepDisplay(); /* value: diag fails -> nothing printed */
    TEST_ASSERT_EQUAL_UINT8(2u, printCnt);

    Dis_StepDisplay(); /* still value phase, row 0 */
    TEST_ASSERT_EQUAL_UINT8(2u, printCnt);
    TEST_ASSERT_EQUAL(DASHDIAG_CH_VEHICLESPEED, lastDashCh);
}

void test_StepDisplay_PrintBusyHoldsRow(void)
{
    printBusy = true;
    Dis_StepDisplay();
    TEST_ASSERT_EQUAL_UINT8(0u, printCnt);
    /* Row did not advance: next step retries the same label */
    printBusy = false;
    Dis_StepDisplay();
    TEST_ASSERT_EQUAL_STRING("A0", lastPrint.string);
}

void test_StepDisplay_ErrResetsTaskAndRow(void)
{
    dashStatus = DASHAPP_ERR;
    actualRow = 1u;
    Dis_HandleDisplay();
    TEST_ASSERT_EQUAL_UINT8(0u, actualRow);
}

void test_StepDisplay_DisabledPageRecoversForward(void)
{
    actualPage = 1u; /* Beta, now disabled */
    specialEnabled = false;
    Dis_StepDisplay();
    TEST_ASSERT_EQUAL_UINT8(2u, actualPage);
    TEST_ASSERT_EQUAL_UINT8(0u, actualRow);
    /* Recovery happened, display resumes on Gamma */
    Dis_StepDisplay();
    TEST_ASSERT_EQUAL_STRING("G0", lastPrint.string);
}

void test_StepDisplay_RoutingPageClearsAndContinues(void)
{
    actualPage = 3u;

    Dis_StepDisplay();
    TEST_ASSERT_EQUAL_UINT8(1u, isRoutingActive);

    Dis_StepDisplay(); /* was != is -> NavApp_Continue */
    TEST_ASSERT_EQUAL_UINT8(1u, wasRoutingActive);
    TEST_ASSERT_EQUAL(1, navContinueCnt);

    Dis_StepDisplay(); /* settled: nothing more */
    TEST_ASSERT_EQUAL_UINT8(1u, wasRoutingActive);
    TEST_ASSERT_EQUAL(1, navContinueCnt);
}

void test_StepDisplay_LeavingRoutingPagePausesAndClears(void)
{
    actualPage = 3u;
    Dis_StepDisplay(); /* routing active */
    TEST_ASSERT_EQUAL_UINT8(1u, isRoutingActive);

    Dis_StepDisplay(); /* Continue: was = is = 1 */
    TEST_ASSERT_EQUAL_UINT8(1u, wasRoutingActive);

    buttons = STALKBUTTONS_DOWN;
    Dis_HandleInput();
    TEST_ASSERT_EQUAL_UINT8(2u, actualPage);
    buttons = STALKBUTTONS_NOEVENT;

    Dis_StepDisplay(); /* was(1) != is(0): Pause + ClearScreen */
    TEST_ASSERT_EQUAL_UINT8(0u, wasRoutingActive);
    TEST_ASSERT_EQUAL(1, navPauseCnt);

    Dis_StepDisplay(); /* now display Gamma */
    TEST_ASSERT_EQUAL_STRING("G0", lastPrint.string);
}

void test_StepDisplay_DashPauseStopsRouting(void)
{
    actualPage = 3u;
    Dis_StepDisplay(); /* routing active */
    TEST_ASSERT_EQUAL_UINT8(1u, isRoutingActive);

    dashStatus = DASHAPP_PAUSE;
    Dis_StepDisplay();
    TEST_ASSERT_EQUAL_UINT8(0u, isRoutingActive);
    TEST_ASSERT_EQUAL_UINT8(0u, wasRoutingActive);
}

void test_Cyclic_RunsInputAndDisplay(void)
{
    buttons = STALKBUTTONS_UP;
    Dis_Cyclic(NULL);
    TEST_ASSERT_EQUAL_UINT8(1u, actualPage);
    TEST_ASSERT_EQUAL_STRING("B0", lastPrint.string);
}

void test_DecodeFrame_Case5_NoLeadingOrExtraSpace(void)
{
    char buf[16];
    uint8_t frameZero[3] = {5u, 10u, 100u};
    uint8_t framePos[3]  = {5u, 10u, 190u};
    uint8_t frameNeg[3]  = {5u, 10u, 95u};
    uint8_t frameHigh[3] = {5u, 10u, 200u};

    TEST_ASSERT_EQUAL_UINT8(3u, Dis_DecodeFrame(buf, frameZero));
    TEST_ASSERT_EQUAL_STRING("0 C", buf);

    TEST_ASSERT_EQUAL_UINT8(4u, Dis_DecodeFrame(buf, framePos));
    TEST_ASSERT_EQUAL_STRING("90 C", buf);

    TEST_ASSERT_EQUAL_UINT8(4u, Dis_DecodeFrame(buf, frameNeg));
    TEST_ASSERT_EQUAL_STRING("-5 C", buf);

    TEST_ASSERT_EQUAL_UINT8(5u, Dis_DecodeFrame(buf, frameHigh));
    TEST_ASSERT_EQUAL_STRING("100 C", buf);
}