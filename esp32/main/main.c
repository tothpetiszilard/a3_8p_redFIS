/* A3 8P Red FIS project 2023 */
#include <stdio.h>
#include <stdint.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_sleep.h"
#include "sdkconfig.h"
#include "bt_app.h"
#include "canWrapper.h"
#include "vwtp.h"
#include "vwtp_cfg.h"
#include "dashapp.h"
#include "navapp.h"
#include "dis.h"
#include "diagcore.h"
#include "kwp.h"
#include "kwp_cfg.h"
#include "sysStates.h"

/* Core 0 is reserved exclusively for Bluetooth (Classic BT audio) and Wi-Fi stacks.
 * All CAN/TWAI interrupts and real-time RedFIS tasks are pinned to Core 1. */
#define REDFIS_CORE_ID              (1)
#define REDFIS_CANTP_TASK_PRIO      (10u)
#define REDFIS_DIAG_TASK_PRIO       (7u)
#define REDFIS_APP_TASK_PRIO        (5u)
#define REDFIS_CANTP_TASK_STACK     (3072u)
#define REDFIS_DIAG_TASK_STACK      (2560u)
#define REDFIS_APP_TASK_STACK       (3072u)
#define REDFIS_APP_BASE_PERIOD_MS   (10u)

static TaskHandle_t canTpTaskHdl = NULL;
static TaskHandle_t diagTaskHdl = NULL;
static TaskHandle_t appTaskHdl = NULL;
static volatile uint8_t shutdownRequested = 0u;
static volatile uint8_t diagParked = 0u;

static void Diag_Task(void *pvParameters)
{
    (void)pvParameters;
    const TickType_t rawPeriod = pdMS_TO_TICKS(KWP_TICK_PERIOD_MS);
    const TickType_t tickPeriod = (rawPeriod > 0u) ? rawPeriod : 1u;
    TickType_t lastTick = xTaskGetTickCount();

    while (1)
    {
        if (0u != __atomic_load_n(&shutdownRequested, __ATOMIC_ACQUIRE))
        {
            __atomic_store_n(&diagParked, 1u, __ATOMIC_RELEASE);
            vTaskSuspend(NULL);
        }

        const TickType_t now = xTaskGetTickCount();
        const TickType_t elapsed = now - lastTick;
        const TickType_t waitTicks = (elapsed >= tickPeriod) ? 0u : (tickPeriod - elapsed);

        (void)ulTaskNotifyTake(pdTRUE, waitTicks);

        if (0u != __atomic_load_n(&shutdownRequested, __ATOMIC_ACQUIRE))
        {
            __atomic_store_n(&diagParked, 1u, __ATOMIC_RELEASE);
            vTaskSuspend(NULL);
        }

        const TickType_t after = xTaskGetTickCount();
        const TickType_t delta = after - lastTick;
        if (delta >= tickPeriod)
        {
            const uint32_t ticks = delta / tickPeriod;
            lastTick += ticks * tickPeriod;
            for (uint32_t t = 0u; t < ticks; t++)
            {
                Kwp_Step(1u);
                Diag_Step(1u);
            }
        }
        else
        {
            Kwp_Step(0u);
            Diag_Step(0u);
        }

        /* Dispatch any newly queued DID request immediately to VWTP */
        Kwp_Step(0u);
    }
}

static void App_Task(void *pvParameters)
{
    (void)pvParameters;
    const TickType_t rawPeriod = pdMS_TO_TICKS(REDFIS_APP_BASE_PERIOD_MS);
    const TickType_t basePeriod = (rawPeriod > 0u) ? rawPeriod : 1u;
    TickType_t lastWakeTime = xTaskGetTickCount();
    uint8_t slotCounter = 0u;

    while (1)
    {
        /* 10 ms slot: DashApp & NavApp protocol state machines */
        DashApp_Cyclic(NULL);
        #if (0 != CONFIG_VWTP_NAV_ROUTING)
        NavApp_Cyclic(NULL);
        #endif

        /* 50 ms slot: Stalk button input handling */
        if (0u == (slotCounter % 5u))
        {
            Dis_HandleInput();
        }

        /* 100 ms slot: Deterministic ignition-off deep sleep handshake */
        if (0u == (slotCounter % 10u))
        {
            if (0u != SysStates_ShouldShutdown())
            {
                /* Quiesce Diag first so no task can be inside Can_Write() during Can_DeInit() */
                __atomic_store_n(&shutdownRequested, 1u, __ATOMIC_RELEASE);
                if (NULL != diagTaskHdl)
                {
                    xTaskNotifyGive(diagTaskHdl);
                    while (0u == __atomic_load_n(&diagParked, __ATOMIC_ACQUIRE))
                    {
                        vTaskDelay(1u);
                    }
                }
                /* Hand off final CAN teardown + deep sleep to CanTp (sole remaining active Core 1 task) */
                (void)xTaskNotify(canTpTaskHdl, CAN_EVT_SHUTDOWN, eSetBits);
                vTaskSuspend(NULL);
            }
        }

        /* 300 ms slot: DIS display refresh state machine */
        if (0u == (slotCounter % 30u))
        {
            Dis_StepDisplay();
        }

        slotCounter = (uint8_t)((slotCounter + 1u) % 30u);
        vTaskDelayUntil(&lastWakeTime, basePeriod);
    }
}

static void CanTp_Task(void *pvParameters)
{
    (void)pvParameters;
    const TickType_t rawPeriod = pdMS_TO_TICKS(VWTP_TICK_PERIOD_MS);
    const TickType_t tickPeriod = (rawPeriod > 0u) ? rawPeriod : 1u;

    /* Initialize all Core 1 components in deterministic order before enabling TWAI interrupts on Core 1 */
    VwTp_Init();
    DashApp_Init();
    #if (0 != CONFIG_VWTP_NAV_ROUTING)
    NavApp_Init();
    #endif
    Dis_Init();
    Can_Init();

    BaseType_t diagCreated = xTaskCreatePinnedToCore(
        Diag_Task, "Diag", REDFIS_DIAG_TASK_STACK, NULL, REDFIS_DIAG_TASK_PRIO, &diagTaskHdl, REDFIS_CORE_ID);
    configASSERT(pdPASS == diagCreated);
    Diag_RegisterTask(diagTaskHdl);

    BaseType_t appCreated = xTaskCreatePinnedToCore(
        App_Task, "App", REDFIS_APP_TASK_STACK, NULL, REDFIS_APP_TASK_PRIO, &appTaskHdl, REDFIS_CORE_ID);
    configASSERT(pdPASS == appCreated);

    TickType_t lastTick = xTaskGetTickCount();
    while (1)
    {
        const TickType_t now = xTaskGetTickCount();
        const TickType_t elapsed = now - lastTick;
        const TickType_t waitTicks = (elapsed >= tickPeriod) ? 0u : (tickPeriod - elapsed);
        uint32_t events = 0u;

        (void)xTaskNotifyWait(0u, UINT32_MAX, &events, waitTicks);

        if (0u != (events & CAN_EVT_SHUTDOWN))
        {
            /* Both Diag and App are suspended; safe to tear down TWAI, mute/stop BT, and sleep */
            Can_DeInit();
            BtApp_PrepareDeepSleep();
            SysStates_EnterDeepSleep();
        }

        Can_ProcessEvents();

        const TickType_t after = xTaskGetTickCount();
        const TickType_t delta = after - lastTick;
        if (delta >= tickPeriod)
        {
            const uint32_t ticks = delta / tickPeriod;
            lastTick += ticks * tickPeriod;
            VwTp_Tick((ticks > UINT16_MAX) ? UINT16_MAX : (uint16_t)ticks);
        }
        else
        {
            VwTp_ProcessEvents();
        }
    }
}

void app_main(void)
{
    const uint32_t wakeupReason = esp_sleep_get_wakeup_causes();

    if (wakeupReason & BIT(ESP_SLEEP_WAKEUP_EXT0))
    {
        printf("Wakeup caused by external signal using RTC_IO\n");
    }
    else if (wakeupReason & BIT(ESP_SLEEP_WAKEUP_EXT1))
    {
        printf("Wakeup caused by external signal using RTC_CNTL\n");
    }
    else if (wakeupReason & BIT(ESP_SLEEP_WAKEUP_TIMER))
    {
        printf("Wakeup caused by timer\n");
    }
    else if (wakeupReason & BIT(ESP_SLEEP_WAKEUP_TOUCHPAD))
    {
        printf("Wakeup caused by touchpad\n");
    }
    else if (wakeupReason & BIT(ESP_SLEEP_WAKEUP_ULP))
    {
        printf("Wakeup caused by ULP program\n");
    }
    else
    {
        printf("Wakeup was not caused by deep sleep: 0x%lx\n", wakeupReason);
    }

    /* Initialize Classic BT A2DP Sink/AVRCP & PCM5102A DAC strictly on Core 0 */
    BtApp_Init();

    /* Launch Core 1 real-time CAN/TP/Diag/App subsystem; Core 0 handles BT/I2S audio */
    BaseType_t canTpCreated = xTaskCreatePinnedToCore(
        CanTp_Task, "CanTp", REDFIS_CANTP_TASK_STACK, NULL, REDFIS_CANTP_TASK_PRIO, &canTpTaskHdl, REDFIS_CORE_ID);
    configASSERT(pdPASS == canTpCreated);

    vTaskDelete(NULL);
}
