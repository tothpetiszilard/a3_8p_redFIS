#include "sysStates.h"
#include "esp_sleep.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define SS_SHUTDOWN_TIMEOUT_MS (30000u)

static portMUX_TYPE sysStateMux = portMUX_INITIALIZER_UNLOCKED;
static uint8_t ignitionState_u8 = 0u;
static uint8_t shutdownArmed = 0u;
static TickType_t shutdownStartTick = 0u;

void SysStates_Receive(uint8_t data)
{
    const uint8_t ign = (uint8_t)(data & 0x0Fu);
    const TickType_t now = xTaskGetTickCount();

    taskENTER_CRITICAL(&sysStateMux);
    ignitionState_u8 = ign;
    if (0u != (ign & 6u))
    {
        shutdownArmed = 0u;
    }
    else if (0u == shutdownArmed)
    {
        shutdownArmed = 1u;
        shutdownStartTick = now;
    }
    taskEXIT_CRITICAL(&sysStateMux);
}

uint8_t SysStates_ShouldShutdown(void)
{
    uint8_t due = 0u;
    const TickType_t now = xTaskGetTickCount();

    taskENTER_CRITICAL(&sysStateMux);
    if ((0u != shutdownArmed) && ((TickType_t)(now - shutdownStartTick) >= pdMS_TO_TICKS(SS_SHUTDOWN_TIMEOUT_MS)))
    {
        due = 1u;
    }
    taskEXIT_CRITICAL(&sysStateMux);

    return due;
}

void SysStates_EnterDeepSleep(void)
{
    esp_sleep_enable_ext1_wakeup_io(0x100000000ULL, ESP_EXT1_WAKEUP_ALL_LOW);// PIN 32 is a wakeup source
    vTaskDelay(pdMS_TO_TICKS(100u));
    esp_deep_sleep_start();
}

uint8_t SysStates_GetIgnition(void)
{
    uint8_t ign;
    taskENTER_CRITICAL(&sysStateMux);
    ign = ignitionState_u8;
    taskEXIT_CRITICAL(&sysStateMux);
    return (0u != (ign & 6u)) ? 1u : 0u;
}

