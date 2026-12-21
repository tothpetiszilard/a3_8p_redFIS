
#include "stalkButtons.h"

static uint8_t lastButtons = 0;
static StalkButtons_Type events = STALKBUTTONS_NOEVENT;

StalkButtons_Type StalkButtons_Get(void)
{
    return __atomic_exchange_n(&events, STALKBUTTONS_NOEVENT, __ATOMIC_ACQ_REL);
}

void StalkButtons_Receive(uint8_t buttons)
{
    if (lastButtons != buttons)
    {
        if ((0 != (lastButtons & 0x20u)) && (0 == (buttons & 0x20u)))
        {
            // UP was pressed and now released
            (void)__atomic_fetch_or(&events, STALKBUTTONS_UP, __ATOMIC_RELEASE);
        }
        else if ((0 != (lastButtons & 0x10u)) && (0 == (buttons & 0x10u)))
        {
            // DOWN was pressed and now released
            (void)__atomic_fetch_or(&events, STALKBUTTONS_DOWN, __ATOMIC_RELEASE);
        }
        else if ((0 != (lastButtons & 0x40u)) && (0 == (buttons & 0x40u)))
        {
            // RESET/OK was pressed and now released
            (void)__atomic_fetch_or(&events, STALKBUTTONS_RESET, __ATOMIC_RELEASE);
        }
        else
        {
            // Nothing interesting happened
        }
        lastButtons = buttons;
    }
}