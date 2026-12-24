/* DIS page configuration types and compile-time hooks.
 *
 * The page table itself lives in dis_generated.h, produced by the PC-side
 * configurator (tools/dis-configurator):
 *
 *   python3 -m dis_configurator.cli export project.json -o components/dis/dis_generated.h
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
#ifndef DIS_CFG_NAV_WRAP
 #ifdef CONFIG_DIS_NAV_WRAP
  #define DIS_CFG_NAV_WRAP (1)
 #else
  #define DIS_CFG_NAV_WRAP (0)
 #endif //CONFIG_DIS_NAV_WRAP
#endif //DIS_CFG_NAV_WRAP
#ifndef DIS_CFG_RESET_EXIT_ENTER
 #ifdef CONFIG_DIS_STALKBUTTON_RESET_EXIT_ENTER
  #define DIS_CFG_RESET_EXIT_ENTER (1)
 #else
  #define DIS_CFG_RESET_EXIT_ENTER (0)
 #endif //CONFIG_DIS_STALKBUTTON_RESET_EXIT_ENTER
#endif //DIS_CFG_RESET_EXIT_ENTER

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

#include "dis_generated.h"

#ifndef DIS_CFG_PAGE_TABLE
#define DIS_CFG_PAGE_TABLE disPages
#endif //DIS_CFG_PAGE_TABLE
#define DIS_CFG_PAGE_COUNT ((uint8_t)(sizeof(DIS_CFG_PAGE_TABLE) / sizeof(DIS_CFG_PAGE_TABLE[0])))

extern uint8_t Dis_DecodeFrame(char *p, uint8_t *frameData);

#endif //DIS_CFG_H_