/* Unit tests of the dis core with the optional compile-time hooks enabled:
 *   DIS_CFG_NAV_WRAP = 1        (wrap navigation)
 *   DIS_CFG_RESET_EXIT_ENTER = 1 (RESET button exit/enter handling)
 * Both are defined before dis.c is included, overriding the sdkconfig-based
 * defaults from dis_cfg.h. */

#include "unity.h"
#include <stdbool.h>
#include <string.h>

#define DIS_CFG_NAV_WRAP (1)
#define DIS_CFG_RESET_EXIT_ENTER (1)
#define DIS_CFG_BT_AUDIO_PAGE (0)
#define DIS_CFG_NAV_ROUTING_ENABLER NULL

#include "mock_dashapp.h"
#include "mock_stalkButtons.h"
#include "mock_navapp.h"
#include "mock_enginediag.h"
#include "mock_dashdiag.h"

#define DIS_CFG_PAGE_TABLE disOptPages

#include "dis_cfg.h"

static bool specialEnabled = true;

static bool DisEnabler_Special(void)
{
    return specialEnabled;
}

static const DisRowType disOptRows0[] =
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

static const DisRowType disOptRows1[] =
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

static const DisRowType disOptRows2[] =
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

static const DisPageType disOptPages[] =
{
    { .name = "Alpha", .enable = NULL,              .rowCount = 1u, .rows = disOptRows0 },
    { .name = "Beta",  .enable = DisEnabler_Special, .rowCount = 1u, .rows = disOptRows1 },
    { .name = "Gamma", .enable = NULL,              .rowCount = 1u, .rows = disOptRows2 },
};

#include "dis.c"
#include "dis_decode.c"

static DashApp_ReturnType dashStatus;
static NavApp_ReturnType navPauseStatus;
static StalkButtons_Type buttons;
static Diag_ReturnType diagStatus;
static uint8_t diagData[3u];
static DashApp_ReturnType exitStatus = DASHAPP_OK;

static DashApp_ReturnType DashApp_GetStatus_Callback(int cmock_num_calls)
{
    (void)cmock_num_calls;
    return dashStatus;
}

static NavApp_ReturnType NavApp_Pause_Callback(int cmock_num_calls)
{
    (void)cmock_num_calls;
    return navPauseStatus;
}

static NavApp_ReturnType NavApp_Continue_Callback(int cmock_num_calls)
{
    (void)cmock_num_calls;
    return NAVAPP_OK;
}

static StalkButtons_Type StalkButtons_Get_Callback(int cmock_num_calls)
{
    (void)cmock_num_calls;
    return buttons;
}

static DashApp_ReturnType DashApp_Print_Callback(const DashApp_ContentType *const content, int cmock_num_calls)
{
    (void)content;
    (void)cmock_num_calls;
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
    return exitStatus;
}

static DashApp_ReturnType DashApp_Exit_Callback(int cmock_num_calls)
{
    (void)cmock_num_calls;
    return exitStatus;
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
    navPauseStatus = NAVAPP_OK;
    buttons = STALKBUTTONS_NOEVENT;
    diagStatus = DIAG_OK;
    diagData[0] = 7u;
    diagData[1] = 250u;
    diagData[2] = 5u;
    specialEnabled = true;
    exitStatus = DASHAPP_OK;

    actualPage = 0u;
    actualRow = 0u;
    #if (0 != DIS_CFG_NAV_ROUTING)
    wasRoutingActive = 0u;
    isRoutingActive = 0u;
    #endif
    #if (1 == DIS_CFG_RESET_EXIT_ENTER)
    exited = 0u;
    #endif

    DashApp_GetStatus_Stub(DashApp_GetStatus_Callback);
    NavApp_Pause_Stub(NavApp_Pause_Callback);
    NavApp_Continue_Stub(NavApp_Continue_Callback);
    StalkButtons_Get_Stub(StalkButtons_Get_Callback);
    DashApp_Print_Stub(DashApp_Print_Callback);
    DashApp_ClearScreen_Stub(DashApp_ClearScreen_Callback);
    DashApp_Enter_Stub(DashApp_Enter_Callback);
    DashApp_Exit_Stub(DashApp_Exit_Callback);
    DashDiag_GetChData_Stub(DashDiag_GetChData_Callback);
    EngineDiag_GetChData_Stub(EngineDiag_GetChData_Callback);
}

void tearDown(void)
{
}

void test_Wrap_UpFromRoutingPageWrapsToFirst(void)
{
    buttons = STALKBUTTONS_UP;
    actualPage = 3u; /* routing page (last) */
    Dis_HandleInput();
    TEST_ASSERT_EQUAL_UINT8(0u, actualPage);
}

void test_Wrap_DownFromFirstPageWrapsToRouting(void)
{
    buttons = STALKBUTTONS_DOWN;
    actualPage = 0u;
    Dis_HandleInput();
    TEST_ASSERT_EQUAL_UINT8(3u, actualPage);
}

void test_Wrap_SkipsDisabledPage(void)
{
    specialEnabled = false;
    buttons = STALKBUTTONS_UP;
    actualPage = 0u;
    Dis_HandleInput();
    TEST_ASSERT_EQUAL_UINT8(2u, actualPage);
}

void test_Wrap_DownSkipsDisabledPage(void)
{
    specialEnabled = false;
    buttons = STALKBUTTONS_DOWN;
    actualPage = 2u;
    Dis_HandleInput();
    TEST_ASSERT_EQUAL_UINT8(0u, actualPage);
}

void test_Wrap_FullCycleVisitsAllEnabledPages(void)
{
    /* UP through 0 -> 1 -> 2 -> 3(routing) -> wrap -> 0 */
    buttons = STALKBUTTONS_UP;
    uint8_t page = actualPage;
    uint8_t visited[4] = {0u, 0u, 0u, 0u};
    for (uint8_t i = 0u; i < 4u; i++)
    {
        Dis_HandleInput();
        visited[page] = 1u;
        page = actualPage;
    }
    TEST_ASSERT_EQUAL_UINT8(1u, visited[0]);
    TEST_ASSERT_EQUAL_UINT8(1u, visited[1]);
    TEST_ASSERT_EQUAL_UINT8(1u, visited[2]);
    TEST_ASSERT_EQUAL_UINT8(1u, visited[3]);
}

void test_ExitEnter_FullCycle(void)
{
    buttons = STALKBUTTONS_RESET;
    Dis_HandleInput();
    TEST_ASSERT_EQUAL_UINT8(1u, exited);
    TEST_ASSERT_EQUAL_UINT8(0u, actualRow);

    Dis_HandleInput();
    TEST_ASSERT_EQUAL_UINT8(0u, exited);
}

void test_ExitEnter_ExitFails(void)
{
    exitStatus = DASHAPP_ERR;
    buttons = STALKBUTTONS_RESET;
    Dis_HandleInput();
    TEST_ASSERT_EQUAL_UINT8(0u, exited);
    TEST_ASSERT_EQUAL_UINT8(0u, actualRow);
}

void test_ExitEnter_EnterFails(void)
{
    exited = 1u;
    exitStatus = DASHAPP_ERR;
    buttons = STALKBUTTONS_RESET;
    Dis_HandleInput();
    TEST_ASSERT_EQUAL_UINT8(1u, exited);
}