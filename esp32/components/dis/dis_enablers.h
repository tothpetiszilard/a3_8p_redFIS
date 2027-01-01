/* Enabler functions deciding page availability at runtime.
 *
 * A page whose enabler returns false is skipped during navigation and
 * hidden during display. Enablers are referenced by name from the generated
 * page table (dis_generated.h): the built-in enablers below plus any custom
 * function the application provides (declared by the generated header). */

#ifndef DIS_ENABLERS_H_
#define DIS_ENABLERS_H_

#include "stdbool.h"
#include "stdint.h"
#include "sdkconfig.h"

typedef bool (*DisEnablerFnType)(void);

/* Always available (also the meaning of a NULL enabler) */
extern bool DisEnabler_Always(void);

/* NavApp is connected (RNS-E with custom firmware present) */
#if (1 == CONFIG_DIS_ENABLER_NAV_READY)
extern bool DisEnabler_NavReady(void);
#endif

/* Classic Bluetooth A2DP/AVRCP metadata is currently available */
#if defined(CONFIG_DIS_ENABLER_BT_AUDIO) && (1 == CONFIG_DIS_ENABLER_BT_AUDIO)
extern bool DisEnabler_BtAudioReady(void);
#endif

#endif //DIS_ENABLERS_H_