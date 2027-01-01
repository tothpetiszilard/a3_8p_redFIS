/* DIS page configuration types and compile-time hooks.
 *
 * The page table itself lives in the generated headers, produced by the
 * PC-side configurator (tools/dis-configurator):
 *
 *   dis_generated.h        -- normal configuration (enginediag rows),
 *                             from project.json
 *   dis_generated_bench.h  -- bench configuration (dashdiag rows),
 *                             from project_bench.json
 *
 * CONFIG_BENCH_TEST_MODE selects which one is included (Dis_Init() runs
 * DashDiag_Init() or EngineDiag_Init() accordingly, so the two configurations
 * never mix diag sources):
 *
 *   python3 -m dis_configurator.cli export project.json -o components/dis/dis_generated.h
 *   python3 -m dis_configurator.cli export project_bench.json -o components/dis/dis_generated_bench.h
 *
 * Every compile-time hook below can be overridden per translation unit before
 * this header is included (unit tests use this to swap the page table or to
 * flip navigation options without touching sdkconfig). */

#ifndef DIS_CFG_H_
#define DIS_CFG_H_

#include "stdbool.h"
#include "stddef.h"
#include "stdint.h"
#include "sdkconfig.h"
#include "dashapp.h"
#if (0 != CONFIG_DIS_NAV_ROUTING)
#include "navapp.h"
#endif //CONFIG_DIS_NAV_ROUTING
#include "enginediag.h"
#include "dashdiag.h"
#include "dis_enablers.h"

/* Compile-time hooks (overridable per translation unit) */
#ifndef DIS_CFG_NAV_ROUTING
 #define DIS_CFG_NAV_ROUTING (CONFIG_DIS_NAV_ROUTING)
#endif //DIS_CFG_NAV_ROUTING
#if (0 != DIS_CFG_NAV_ROUTING)
 #ifndef DIS_CFG_NAV_ROUTING_ENABLER
  #if defined(CONFIG_DIS_ENABLER_NAV_READY) && (1 == CONFIG_DIS_ENABLER_NAV_READY)
   #define DIS_CFG_NAV_ROUTING_ENABLER DisEnabler_NavReady
  #else
   #define DIS_CFG_NAV_ROUTING_ENABLER NULL
  #endif
 #endif //DIS_CFG_NAV_ROUTING_ENABLER
#endif //DIS_CFG_NAV_ROUTING
#ifndef DIS_CFG_NAV_WRAP
 #if (0 != CONFIG_DIS_NAV_WRAP)
  #define DIS_CFG_NAV_WRAP (1)
 #else
  #define DIS_CFG_NAV_WRAP (0)
 #endif //CONFIG_DIS_NAV_WRAP
#endif //DIS_CFG_NAV_WRAP
#ifndef DIS_CFG_RESET_EXIT_ENTER
 #if (0 != CONFIG_DIS_STALKBUTTON_RESET_EXIT_ENTER)
  #define DIS_CFG_RESET_EXIT_ENTER (1)
 #else
  #define DIS_CFG_RESET_EXIT_ENTER (0)
 #endif //CONFIG_DIS_STALKBUTTON_RESET_EXIT_ENTER
#endif //DIS_CFG_RESET_EXIT_ENTER
#ifndef DIS_CFG_BT_AUDIO_PAGE
 #if defined(CONFIG_DIS_BT_AUDIO_PAGE) && (0 != CONFIG_DIS_BT_AUDIO_PAGE)
  #define DIS_CFG_BT_AUDIO_PAGE (1)
 #else
  #define DIS_CFG_BT_AUDIO_PAGE (0)
 #endif //CONFIG_DIS_BT_AUDIO_PAGE
#endif //DIS_CFG_BT_AUDIO_PAGE
#if (0 != DIS_CFG_BT_AUDIO_PAGE)
#include "bt_app.h"
#ifndef DIS_CFG_BT_AUDIO_ENABLER
#define DIS_CFG_BT_AUDIO_ENABLER DisEnabler_BtAudioReady
#endif //DIS_CFG_BT_AUDIO_ENABLER
#endif //DIS_CFG_BT_AUDIO_PAGE

/* Diagnostic source feeding a row's value */
typedef enum
{
    DIS_DIAG_SRC_ENGINEDIAG = 0u,
    DIS_DIAG_SRC_DASHDIAG = 1u,
} DisDiagSrcType;

typedef struct
{
    DisDiagSrcType src;
    uint8_t ch;
    uint16_t timeout;
} DisDiagRefType;

typedef struct
{
    DashApp_ContentType label;
    DashApp_ContentType value;
    DisDiagRefType diag;
} DisRowType;

typedef struct
{
    const char *const name;
    const DisEnablerFnType enable; /* NULL: always enabled */
    const uint8_t rowCount;
    const DisRowType *const rows;
} DisPageType;

#if (1 == CONFIG_BENCH_TEST_MODE)
#include "dis_generated_bench.h"
#else
#include "dis_generated.h"
#endif //CONFIG_BENCH_TEST_MODE

#ifndef DIS_CFG_PAGE_TABLE
#define DIS_CFG_PAGE_TABLE disPages
#endif //DIS_CFG_PAGE_TABLE
#define DIS_CFG_PAGE_COUNT ((uint8_t)(sizeof(DIS_CFG_PAGE_TABLE) / sizeof(DIS_CFG_PAGE_TABLE[0])))

extern uint8_t Dis_DecodeFrame(char *p, uint8_t *frameData);

#endif //DIS_CFG_H_