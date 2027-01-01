#include "dis_enablers.h"
#include "sdkconfig.h"

#if (1 == CONFIG_DIS_ENABLER_NAV_READY)
#include "navapp.h"
#endif

#if defined(CONFIG_DIS_ENABLER_BT_AUDIO) && (1 == CONFIG_DIS_ENABLER_BT_AUDIO)
#include "bt_app.h"
#endif

bool DisEnabler_Always(void)
{
    return true;
}

#if (1 == CONFIG_DIS_ENABLER_NAV_READY)
bool DisEnabler_NavReady(void)
{
    return (NAVAPP_ERR != NavApp_GetStatus());
}
#endif

#if defined(CONFIG_DIS_ENABLER_BT_AUDIO) && (1 == CONFIG_DIS_ENABLER_BT_AUDIO)
bool DisEnabler_BtAudioReady(void)
{
    return BtApp_IsMetadataAvailable();
}
#endif