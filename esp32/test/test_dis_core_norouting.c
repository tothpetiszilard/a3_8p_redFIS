/* Unit tests of the dis core with NAV routing disabled:
 *   DIS_CFG_NAV_ROUTING = 0
 * The routing (virtual last) page does not exist; navigation clamps at the
 * last real page and display goes straight to the page table. */

#include "unity.h"
#include <stdbool.h>
#include <string.h>

#define DIS_CFG_NAV_ROUTING (0)
#define DIS_CFG_BT_AUDIO_PAGE (0)

#include "mock_dashapp.h"
#include "mock_stalkButtons.h"
#include "mock_navapp.h"
#include "mock_enginediag.h"
#include "mock_dashdiag.h"

#define DIS_CFG_PAGE_TABLE disNrPages

#include "dis_cfg.h"

static const DisRowType disNrRows0[] =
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
};

static const DisRowType disNrRows1[] =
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
            .src = DIS_DIAG_SRC_DASHDIAG, .ch = DASHDIAG_CH_OILPRESSURE, .timeout = 10000u,
        },
    },
};

static const DisPageType disNrPages[] =
{
    { .name = "Alpha", .enable = NULL, .rowCount = 1u, .rows = disNrRows0 },
    { .name = "Beta",  .enable = NULL, .rowCount = 1u, .rows = disNrRows1 },
};

#include "dis.c"
#include "dis_decode.c"

static DashApp_ReturnType dashStatus;
static StalkButtons_Type buttons;
static Diag_ReturnType diagStatus;
static uint8_t diagData[3u];

static DashApp_ContentType lastPrint;
static uint32_t printCnt;

static DashApp_ReturnType DashApp_GetStatus_Callback(int cmock_num_calls)
{
    (void)cmock_num_calls;
    return dashStatus;
}

static StalkButtons_Type StalkButtons_Get_Callback(int cmock_num_calls)
{
    (void)cmock_num_calls;
    return buttons;
}

static DashApp_ReturnType DashApp_Print_Callback(const DashApp_ContentType *const content, int cmock_num_calls)
{
    (void)cmock_num_calls;
    lastPrint = *content;
    printCnt++;
    return DASHAPP_OK;
}

static Diag_ReturnType DashDiag_GetChData_Callback(const DashDiag_ChannelIdType ch, uint8_t * dataPtr, uint32_t timeout, int cmock_num_calls)
{
    (void)ch;
    (void)timeout;
    (void)cmock_num_calls;
    memcpy(dataPtr, diagData, 3u);
    return diagStatus;
}

static Diag_ReturnType EngineDiag_GetChData_Callback(const EngineDiag_ChannelIdType ch, uint8_t * dataPtr, uint32_t timeout, int cmock_num_calls)
{
    (void)ch;
    (void)timeout;
    (void)cmock_num_calls;
    memcpy(dataPtr, diagData, 3u);
    return diagStatus;
}

void setUp(void)
{
    dashStatus = DASHAPP_OK;
    buttons = STALKBUTTONS_NOEVENT;
    diagStatus = DIAG_OK;
    diagData[0] = 7u;
    diagData[1] = 250u;
    diagData[2] = 5u;

    printCnt = 0u;
    memset(&lastPrint, 0, sizeof(lastPrint));

    actualPage = 0u;
    actualRow = 0u;
    dspTask = DIS_TASK_LABELS;

    DashApp_GetStatus_Stub(DashApp_GetStatus_Callback);
    StalkButtons_Get_Stub(StalkButtons_Get_Callback);
    DashApp_Print_Stub(DashApp_Print_Callback);
    DashDiag_GetChData_Stub(DashDiag_GetChData_Callback);
    EngineDiag_GetChData_Stub(EngineDiag_GetChData_Callback);
}

void tearDown(void)
{
}

void test_NoRouting_TotalPagesHasNoRoutingPage(void)
{
    buttons = STALKBUTTONS_UP;
    actualPage = 1u; /* last real page */
    Dis_HandleInput();
    TEST_ASSERT_EQUAL_UINT8(1u, actualPage);
}

void test_NoRouting_DownFromFirstStays(void)
{
    buttons = STALKBUTTONS_DOWN;
    actualPage = 0u;
    Dis_HandleInput();
    TEST_ASSERT_EQUAL_UINT8(0u, actualPage);
}

void test_NoRouting_UpWalksRealPages(void)
{
    buttons = STALKBUTTONS_UP;
    Dis_HandleInput();
    TEST_ASSERT_EQUAL_UINT8(1u, actualPage);
}

void test_NoRouting_StepDisplayShowsPageDirectly(void)
{
    Dis_StepDisplay();
    TEST_ASSERT_EQUAL_UINT8(1u, printCnt);
    TEST_ASSERT_EQUAL_STRING("A0", lastPrint.string);
}

void test_NoRouting_DashErrDoesNotPauseNav(void)
{
    /* Without routing there is no NavApp_Pause() on the error path */
    dashStatus = DASHAPP_ERR;
    buttons = STALKBUTTONS_NOEVENT;
    Dis_HandleInput();
    TEST_ASSERT_EQUAL_UINT8(0u, actualPage);
    TEST_ASSERT_EQUAL_UINT8(0u, printCnt);
}