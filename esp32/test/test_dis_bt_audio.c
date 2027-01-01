/* Unit tests for the Bluetooth Audio metadata DIS page and enabler.
 *
 * Includes real dis.c, dis_enablers.c, and dis_decode.c with
 * DIS_CFG_BT_AUDIO_PAGE = 1 and DIS_CFG_NAV_ROUTING = 1, mocking
 * bt_app, dashapp, stalkButtons, navapp, enginediag, and dashdiag. */

#include "unity.h"
#include <stdbool.h>
#include <string.h>

#define DIS_CFG_NAV_ROUTING   (1)
#define DIS_CFG_BT_AUDIO_PAGE (1)

#include "mock_bt_app.h"
#include "mock_dashapp.h"
#include "mock_stalkButtons.h"
#include "mock_navapp.h"
#include "mock_enginediag.h"
#include "mock_dashdiag.h"

#define DIS_CFG_PAGE_TABLE disBtTestPages

#include "dis_cfg.h"

static const DisRowType disBtRows0[] =
{
    {
        .label = {
            .mode = DASHAPP_ADD, .posX = 1u, .posY = 11u,
            .string = "IAT:", .len = 4u, .ft = DASHAPP_FONT_S,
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

static const DisPageType disBtTestPages[] =
{
    { .name = "Status", .enable = NULL, .rowCount = 1u, .rows = disBtRows0 },
};

#include "dis_enablers.c"
#include "dis.c"
#include "dis_decode.c"

static DashApp_ReturnType dashStatus;
static NavApp_ReturnType navStatus;
static NavApp_ReturnType navPauseStatus;
static StalkButtons_Type buttons;
static BtApp_MetadataType mockMeta;
static DashApp_ContentType printed[8];
static uint32_t printCnt;
static uint32_t clearCnt;

static bool BtApp_IsMetadataAvailable_Callback(int cmock_num_calls)
{
    (void)cmock_num_calls;
    return (mockMeta.connected && mockMeta.hasMetadata);
}

static bool BtApp_GetMetadata_Callback(BtApp_MetadataType *out, int cmock_num_calls)
{
    (void)cmock_num_calls;
    if (NULL == out)
    {
        return false;
    }
    *out = mockMeta;
    return (mockMeta.connected && mockMeta.hasMetadata);
}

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
    if (printCnt < 8u)
    {
        printed[printCnt] = *content;
    }
    printCnt++;
    return DASHAPP_OK;
}

static DashApp_ReturnType DashApp_ClearScreen_Callback(int cmock_num_calls)
{
    (void)cmock_num_calls;
    clearCnt++;
    return DASHAPP_OK;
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

static NavApp_ReturnType NavApp_GetStatus_Callback(int cmock_num_calls)
{
    (void)cmock_num_calls;
    return navStatus;
}

static Diag_ReturnType DashDiag_Init_Callback(int cmock_num_calls)
{
    (void)cmock_num_calls;
    return DIAG_OK;
}

static Diag_ReturnType EngineDiag_Init_Callback(int cmock_num_calls)
{
    (void)cmock_num_calls;
    return DIAG_OK;
}

static Diag_ReturnType DashDiag_GetChData_Callback(const DashDiag_ChannelIdType ch, uint8_t *dataPtr, uint32_t timeout, int cmock_num_calls)
{
    (void)ch;
    (void)timeout;
    (void)cmock_num_calls;
    dataPtr[0] = 7u;
    dataPtr[1] = 100u;
    dataPtr[2] = 1u;
    return DIAG_OK;
}

void setUp(void)
{
    dashStatus = DASHAPP_OK;
    navStatus = NAVAPP_OK;
    navPauseStatus = NAVAPP_OK;
    buttons = STALKBUTTONS_NOEVENT;
    memset(&mockMeta, 0, sizeof(mockMeta));
    memset(printed, 0, sizeof(printed));
    printCnt = 0u;
    clearCnt = 0u;

    BtApp_IsMetadataAvailable_Stub(BtApp_IsMetadataAvailable_Callback);
    BtApp_GetMetadata_Stub(BtApp_GetMetadata_Callback);
    DashApp_GetStatus_Stub(DashApp_GetStatus_Callback);
    StalkButtons_Get_Stub(StalkButtons_Get_Callback);
    DashApp_Print_Stub(DashApp_Print_Callback);
    DashApp_ClearScreen_Stub(DashApp_ClearScreen_Callback);
    NavApp_Pause_Stub(NavApp_Pause_Callback);
    NavApp_Continue_Stub(NavApp_Continue_Callback);
    NavApp_GetStatus_Stub(NavApp_GetStatus_Callback);
    DashDiag_Init_Stub(DashDiag_Init_Callback);
    EngineDiag_Init_Stub(EngineDiag_Init_Callback);
    DashDiag_GetChData_Stub(DashDiag_GetChData_Callback);

    Dis_Init();
}

void tearDown(void)
{
}

void test_BtAudioPage_SkippedWhenMetadataUnavailable(void)
{
    mockMeta.connected = false;
    mockMeta.hasMetadata = false;

    buttons = STALKBUTTONS_UP;
    Dis_HandleInput();
    /* Skips BT Audio (page 1) and lands directly on Nav Routing (page 2) */
    TEST_ASSERT_EQUAL_UINT8(2u, actualPage);

    buttons = STALKBUTTONS_DOWN;
    Dis_HandleInput();
    /* Skips BT Audio going back and lands on Status (page 0) */
    TEST_ASSERT_EQUAL_UINT8(0u, actualPage);
}

void test_BtAudioPage_ReachableAndRendersMetadata(void)
{
    mockMeta.connected = true;
    mockMeta.hasMetadata = true;
    mockMeta.playback = BT_APP_PLAYBACK_PLAYING;
    mockMeta.revision = 1u;
    strcpy(mockMeta.title, "Bohemian Rhapsody");
    strcpy(mockMeta.artist, "Queen");
    strcpy(mockMeta.album, "");

    buttons = STALKBUTTONS_UP;
    Dis_HandleInput();
    TEST_ASSERT_EQUAL_UINT8(DIS_BT_AUDIO_PAGE_IDX, actualPage);

    /* Step 1: clears screen and snapshots metadata */
    Dis_StepDisplay();
    TEST_ASSERT_EQUAL_UINT32(1u, clearCnt);
    TEST_ASSERT_EQUAL_UINT32(0u, printCnt);

    /* Step 2: play glyph (small font dec 105 = 0x69, raw mode) */
    Dis_StepDisplay();
    TEST_ASSERT_EQUAL_UINT32(1u, printCnt);
    TEST_ASSERT_EQUAL(DASHAPP_ADD_RAW, printed[0].mode);
    TEST_ASSERT_EQUAL_UINT8(1u, printed[0].len);
    TEST_ASSERT_EQUAL_HEX8(0x69u, (uint8_t)printed[0].string[0]);
    TEST_ASSERT_EQUAL_UINT8(DASHAPP_FONT_S, printed[0].ft);

    /* Step 3: title truncated to 13 chars */
    Dis_StepDisplay();
    TEST_ASSERT_EQUAL_UINT32(2u, printCnt);
    TEST_ASSERT_EQUAL_STRING("Bohemian Rhap", printed[1].string);

    /* Step 4: artist */
    Dis_StepDisplay();
    TEST_ASSERT_EQUAL_UINT32(3u, printCnt);
    TEST_ASSERT_EQUAL_STRING("Queen", printed[2].string);

    /* Step 5: empty album is skipped, no redundant prints on idle */
    Dis_StepDisplay();
    TEST_ASSERT_EQUAL_UINT32(3u, printCnt);
}

void test_BtAudioPage_RedrawsOnMetadataRevisionChange(void)
{
    mockMeta.connected = true;
    mockMeta.hasMetadata = true;
    mockMeta.playback = BT_APP_PLAYBACK_PLAYING;
    mockMeta.revision = 1u;
    strcpy(mockMeta.title, "Track One");
    strcpy(mockMeta.artist, "Artist A");

    actualPage = DIS_BT_AUDIO_PAGE_IDX;
    Dis_StepDisplay(); /* clear */
    Dis_StepDisplay(); /* BT Play */
    Dis_StepDisplay(); /* Track One */
    Dis_StepDisplay(); /* Artist A */
    TEST_ASSERT_EQUAL_UINT32(1u, clearCnt);
    TEST_ASSERT_EQUAL_UINT32(3u, printCnt);

    /* Track changes -> revision bumps */
    mockMeta.playback = BT_APP_PLAYBACK_PAUSED;
    mockMeta.revision = 2u;
    strcpy(mockMeta.title, "Track Two");
    strcpy(mockMeta.artist, "Artist B");

    Dis_StepDisplay(); /* clears screen for new track */
    TEST_ASSERT_EQUAL_UINT32(2u, clearCnt);

    Dis_StepDisplay();
    TEST_ASSERT_EQUAL(DASHAPP_ADD_RAW, printed[3].mode);
    TEST_ASSERT_EQUAL_UINT8(1u, printed[3].len);
    TEST_ASSERT_EQUAL_HEX8(0x13u, (uint8_t)printed[3].string[0]);
    Dis_StepDisplay();
    TEST_ASSERT_EQUAL_STRING("Track Two", printed[4].string);

    /* Stopped playback uses 0x1D audio glyph */
    mockMeta.playback = BT_APP_PLAYBACK_STOPPED;
    mockMeta.revision = 3u;
    Dis_StepDisplay(); /* clear */
    Dis_StepDisplay(); /* 0x1D */
    TEST_ASSERT_EQUAL(DASHAPP_ADD_RAW, printed[5].mode);
    TEST_ASSERT_EQUAL_UINT8(1u, printed[5].len);
    TEST_ASSERT_EQUAL_HEX8(0x1Du, (uint8_t)printed[5].string[0]);
}

void test_BtAudioPage_DisconnectRecoversAndClearsScreen(void)
{
    mockMeta.connected = true;
    mockMeta.hasMetadata = true;
    mockMeta.revision = 1u;
    strcpy(mockMeta.title, "Hello");

    actualPage = DIS_BT_AUDIO_PAGE_IDX;
    Dis_StepDisplay(); /* clear + mark wasBtAudioActive = 1 */
    Dis_StepDisplay(); /* header */
    TEST_ASSERT_EQUAL_UINT32(1u, clearCnt);
    TEST_ASSERT_EQUAL_UINT32(1u, printCnt);

    /* Phone disconnects while viewing BT Audio page */
    mockMeta.connected = false;
    mockMeta.hasMetadata = false;

    /* Recovers back to the last enabled page before BT Audio (Status = 0) and clears screen */
    Dis_StepDisplay();
    TEST_ASSERT_EQUAL_UINT8(0u, actualPage);
    TEST_ASSERT_EQUAL_UINT32(2u, clearCnt);
    TEST_ASSERT_EQUAL_UINT32(1u, printCnt);

    /* Next step draws Status label cleanly */
    Dis_StepDisplay();
    TEST_ASSERT_EQUAL_UINT32(2u, printCnt);
    TEST_ASSERT_EQUAL_STRING("IAT:", printed[1].string);

    /* Manual navigation back to Status (page 0) from BT Audio also clears screen cleanly */
    mockMeta.connected = true;
    mockMeta.hasMetadata = true;
    actualPage = DIS_BT_AUDIO_PAGE_IDX;
    wasBtAudioActive = 1u;
    buttons = STALKBUTTONS_DOWN;
    Dis_HandleInput();
    TEST_ASSERT_EQUAL_UINT8(0u, actualPage);

    clearCnt = 0u;
    printCnt = 0u;
    Dis_StepDisplay(); /* clears BT text before drawing Status */
    TEST_ASSERT_EQUAL_UINT32(1u, clearCnt);
    TEST_ASSERT_EQUAL_UINT32(0u, printCnt);

    Dis_StepDisplay(); /* draws Status label */
    TEST_ASSERT_EQUAL_UINT32(1u, printCnt);
    TEST_ASSERT_EQUAL_STRING("IAT:", printed[0].string);
}

void test_SanitizeText_TransliteratesUtf8AndStripsUnsupported(void)
{
    char out[16];
    uint8_t len;

    len = Dis_SanitizeText(out, 13u, "Őszi űrhajó");
    TEST_ASSERT_EQUAL_STRING("Oszi urhajo", out);
    TEST_ASSERT_EQUAL_UINT8(11u, len);

    len = Dis_SanitizeText(out, 13u, "\xF0\x9F\x8E\xB5 Rock \xE2\x80\x93 Roll");
    TEST_ASSERT_EQUAL_STRING("Rock - Roll", out);
    TEST_ASSERT_EQUAL_UINT8(11u, len);

    len = Dis_SanitizeText(out, 13u, "A{B}|C~D");
    TEST_ASSERT_EQUAL_STRING("A(B)/C-D", out);
    TEST_ASSERT_EQUAL_UINT8(8u, len);
}

void test_UpWithoutBtOrNav_StaysOnStatusPage(void)
{
    mockMeta.connected = false;
    mockMeta.hasMetadata = false;
    navStatus = NAVAPP_ERR;

    buttons = STALKBUTTONS_UP;
    Dis_HandleInput();
    /* Neither BT Audio nor Nav Routing is ready -> stays on Status (page 0) */
    TEST_ASSERT_EQUAL_UINT8(0u, actualPage);
}

void test_LeavingNavRoutingWhenNavErr_RecoversCleanly(void)
{
    /* Simulate being on Nav Routing while NavApp drops to NAVAPP_ERR */
    navStatus = NAVAPP_ERR;
    navPauseStatus = NAVAPP_ERR;
    actualPage = DIS_NAV_ROUTING_PAGE_IDX;
    isRoutingActive = 1u;
    wasRoutingActive = 1u;

    /* Dis_StepDisplay detects Nav not ready, recovers to page 0, clears routing */
    Dis_StepDisplay();
    TEST_ASSERT_EQUAL_UINT8(0u, actualPage);
    TEST_ASSERT_EQUAL_UINT8(0u, isRoutingActive);
    TEST_ASSERT_EQUAL_UINT8(0u, wasRoutingActive);
    TEST_ASSERT_EQUAL_UINT32(1u, clearCnt);

    /* Next step draws Status page cleanly */
    Dis_StepDisplay();
    TEST_ASSERT_EQUAL_UINT32(1u, printCnt);
    TEST_ASSERT_EQUAL_STRING("IAT:", printed[0].string);
}
