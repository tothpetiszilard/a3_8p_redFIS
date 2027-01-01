# ESP32 Scheduling, Interrupt, and CAN Architecture

This document describes the real-time scheduling model, core affinity, interrupt handling, synchronization rules, and VW TP2.0 / KWP2000 timing design of the ESP32 RedFIS firmware.

---

## 1. Design Goals & Dual-Core Partitioning

The ESP32's two Xtensa cores are strictly partitioned by workload domain so real-time automotive CAN handling and future wireless/audio workloads never contend for CPU time or interrupts:

| Core | Role | Residents |
|---|---|---|
| **Core 0 (`PRO_CPU`)** | Classic Bluetooth Audio & I2S DAC | Classic BT BR/EDR controller (`CONFIG_BTDM_CTRL_PINNED_TO_CORE_0`), Bluedroid host (`CONFIG_BT_BLUEDROID_PINNED_TO_CORE_0`), `BtAppTask`, `BtI2STask` + I2S0 DMA ISR (PCM5102A DAC), ESP-IDF `esp_timer` task, boot-only `app_main()` (deletes itself after initializing BT on Core 0 and spawning Core 1). **Zero RedFIS CAN/Diag/DIS tasks and zero CAN interrupts run on Core 0.** |
| **Core 1 (`APP_CPU`)** | Real-Time CAN, Diagnostics & FIS Display | TWAI hardware ISR + 3 deterministic RedFIS FreeRTOS tasks (`CanTp`, `Diag`, `App`). |

FreeRTOS runs at **`CONFIG_FREERTOS_HZ = 1000`** (`1 ms` tick period), providing 1 ms deterministic timing resolution for VW TP2.0 inter-frame spacing (`T3`), timeouts (`T1`), and periodic task slots.

---

## 2. Interrupt Architecture (Core 1)

All CAN/TWAI interrupt handling is isolated on **Core 1** and optimized for minimum latency and zero spurious wakeups ([`components/can/canWrapper.c`](./components/can/canWrapper.c)):

- **Core 1 IRQ Binding**: On ESP32, `esp_intr_alloc()` binds an interrupt to the CPU core that calls it. `Can_Init()` is executed inside `CanTp_Task` on Core 1 (enforced via `configASSERT(1 == xPortGetCoreID())`) so `twai_new_node_onchip()` always installs the TWAI ISR on **Core 1**.
- **Interrupt Priority**: Configured with `intr_priority = 2` (medium-high level within `ESP_INTR_FLAG_LOWMED`), giving deterministic preemption over level-1 interrupts on Core 1 while staying below NMI/watchdog levels.
- **IRAM Placement**: [`sdkconfig`](./sdkconfig) enables `CONFIG_TWAI_ISR_IN_IRAM=y`, `CONFIG_TWAI_IO_FUNC_IN_IRAM=y`, and `CONFIG_TWAI_OBJ_CACHE_SAFE=y`. The TWAI ISR, TX submission path, and callbacks (`Can_RxDoneCb`, `Can_TxDoneCb`, `Can_StateChangeCb`) execute from IRAM without SPI flash cache-miss stalls. (`CONFIG_TWAI_ISR_CACHE_SAFE` and `CONFIG_FREERTOS_IN_IRAM` remain disabled to preserve IRAM for Classic BT/Wi-Fi.)
- **Two-Stage RX Filtering**:
  1. **Hardware dual mask filter** rejects >90% of bus traffic in silicon before raising an IRQ (`0x35F`/`0x575` on Filter 1; `0x201`/`0x207`/`0x300`/`0x6C1`–`0x6C3` on Filter 2).
  2. **O(1) ISR software allowlist** (`Can_IsRxIdWanted()`) checks `0x35F`, `0x575`, and 4 atomically updated dynamic VWTP RX ID slots (`Can_SetDynamicRxId()`). Unrelated bus frames passing the coarse 4-bit hardware mask are dropped in < 1 µs inside the ISR without touching the ring buffer or waking any task.
- **Lock-Free SPSC RX Ring & Direct Task Notification**:
  - `Can_RxDoneCb` writes accepted frames into a **32-entry static DRAM ring buffer** (`canRxRing`, power-of-2 masked, single-producer ISR → single-consumer `CanTp` task with acquire/release atomics) and wakes `CanTp` via `xTaskNotifyFromISR(..., CAN_EVT_RX, eSetBits, ...)`.
  - Multiple frames drained in one hardware FIFO burst coalesce into a single task wakeup.
- **Full-Block Static TX Pool & Bus-Off Recovery**:
  - TX pool and hardware TX queue depth are **16 frames** (a full 15-frame TP2.0 block `BS = 0x0F` plus 1 control/ACK frame), backed by a static DRAM FreeRTOS queue (`xQueueCreateStatic`) to prevent heap fragmentation.
  - `Can_StateChangeCb` notifies `CanTp` immediately (`CAN_EVT_BUS_OFF`) upon entering `TWAI_ERROR_BUS_OFF`, triggering deterministic recovery without waiting for a TX timeout.

---

## 3. Core 1 Task Table & Priority Hierarchy

All RedFIS OS tasks are created and configured centrally in [`main/main.c`](./main/main.c). Every component (`vwtp`, `kwp2000`, `diagcore`, `dashapp`, `navapp`, `dis`, `sysState`) is an OS-agnostic state machine driven by these 3 tasks:

| Task | Core | Priority | Stack | Scheduling Model | Responsibilities |
|---|---:|---:|---:|---|---|
| **`CanTp`** | 1 | **10** | 3072 B | Event-driven (`xTaskNotifyWait`) + drift-free **1 ms** anchored tick | Drains CAN RX ring, handles Bus-Off recovery, dispatches stalk/ignition/VWTP RX, runs VWTP TX/ACK/timeout/keepalive & callbacks (`VwTp_ProcessEvents`, `VwTp_Tick`). |
| **`Diag`** | 1 | **7** | 2560 B | Event-driven (`ulTaskNotifyTake`) + drift-free **10 ms** anchored tick | Merged `Kwp2000` + `DiagCore` state machines (`Kwp_Step`, `Diag_Step`): ECU connection, `0x10`/`0x1A`/`0x31`/`0x21`/`0x3E` KWP2000 sequencing, DID caching into `EngineDiag` / `DashDiag`. |
| **`App`** | 1 | **5** | 3072 B | Strictly periodic `vTaskDelayUntil` (**10 ms** base period) | Merged `DashApp` + `NavApp` + `Dis` + `SysStates` shutdown monitor in deterministic sub-slots (10 ms / 50 ms / 100 ms / 300 ms). |
| `IDLE1` | 1 | **0** | — | Idle | Feeds Core 1 Task Watchdog (`CONFIG_ESP_TASK_WDT_CHECK_IDLE_TASK_CPU1`). |

### Priority Spacing Rationale
- ESP-IDF Wi-Fi/BT system tasks run at priorities **18–23** (on Core 0); FreeRTOS `Tmr Svc` and `app_main` run at priority **1**.
- Placing Core 1 application tasks at **10 (`CanTp`)**, **7 (`Diag`)**, and **5 (`App`)** enforces strict rate-monotonic / deadline-monotonic ordering (transport > diagnostics > HMI) while leaving open priority slots (`8–9`, `6`, `2–4`) for future tasks such as a BT-to-DIS metadata bridge without renumbering.
- Consolidating the original 8 tasks (including the dynamically spawned/deleted `ShutdownHook` task) down to 3 static tasks reduces task stack RAM from **16,384 B → 8,704 B** (~7.7 KB internal DRAM saved for Classic BT A2DP buffers) and eliminates runtime task allocation/deletion.

---

## 4. Deterministic Scheduling Mechanics

### 4.1 Startup Sequence (Zero Arbitrary Sleep Delays)
1. `app_main()` runs on Core 0, logs the wakeup cause, initializes Classic BT A2DP Sink/AVRCP and PCM5102A DAC pins (`BtApp_Init()` on Core 0), spawns `CanTp_Task` on Core 1, and deletes itself (`vTaskDelete(NULL)`).
2. `CanTp_Task` (Core 1) initializes all subsystems in strict dependency order before enabling CAN interrupts:
   1. `VwTp_Init()` — initializes channels and loads static RX IDs into the ISR filter.
   2. `DashApp_Init()`, `NavApp_Init()` (when `CONFIG_VWTP_NAV_ROUTING` is enabled).
   3. `Dis_Init()` → `EngineDiag_Init()` / `DashDiag_Init()` → `Diag_Init()` → `Kwp_Init()`.
   4. `Can_Init()` — allocates the TWAI ISR on Core 1, configures hardware filters, enables TWAI.
   5. Spawns `Diag_Task` (registers its handle via `Diag_RegisterTask()`) and `App_Task`, then enters the `CanTp` real-time loop.

### 4.2 Hybrid Event-Driven + Drift-Free Anchored Tick (`CanTp` & `Diag`)
Both `CanTp_Task` (1 ms period) and `Diag_Task` (10 ms period) follow the same rollover-safe anchored deadline pattern:

```text
lastTick = xTaskGetTickCount()
loop:
    elapsed   = xTaskGetTickCount() - lastTick
    waitTicks = (elapsed >= period) ? 0 : (period - elapsed)

    wait for direct task notification up to waitTicks

    process immediate events (RX frames, TX requests, callbacks)

    delta = xTaskGetTickCount() - lastTick
    if delta >= period:
        ticks = delta / period
        lastTick += ticks * period          // phase-locked, zero cumulative drift
        advance deterministic timers(ticks)
```

- **Low latency when events occur**: Incoming CAN frames, TX requests (`VwTp_Send` → `Can_NotifyTxPending`), KWP replies, or DID requests wake the target task immediately (< 100–200 µs) without waiting for the next polling period.
- **Zero timer drift**: Because `lastTick` advances strictly in multiples of `period`, mid-period event wakeups never stretch or compress `T1`, `T3`, keepalive, or retry timers.
- **Zero blocking delays inside state machines**: All retries, reconnect backoffs, and close cool-downs use non-blocking tick counters so ignition-off or deinit is handled within a single tick.

### 4.3 Multi-Rate Periodic Scheduler (`App`)
`App_Task` runs a strictly periodic **`vTaskDelayUntil(&lastWakeTime, 10 ms)`** loop with a modulo-30 slot counter (`slotCounter = (slotCounter + 1) % 30`, common multiple of 1, 5, 10, and 30):

| Slot Modulo | Period | Action |
|---|---:|---|
| Every tick | **10 ms** | `DashApp_Cyclic(NULL)` and `NavApp_Cyclic(NULL)` (if nav routing enabled) |
| `slotCounter % 5 == 0` | **50 ms** | `Dis_HandleInput()` — polls stalk buttons for responsive page/menu control |
| `slotCounter % 10 == 0` | **100 ms** | `SysStates_ShouldShutdown()` — checks 30 s continuous ignition-off timer; on expiry quiesces `Diag`, signals `CAN_EVT_SHUTDOWN` to `CanTp` and suspends `App` so `CanTp` runs `Can_DeInit()` and `SysStates_EnterDeepSleep()` with zero concurrent CAN callers |
| `slotCounter % 30 == 0` | **300 ms** | `Dis_StepDisplay()` — paced FIS label/value redraw state machine |

---

## 5. End-to-End Event Flow

### Diagnostic Measuring Block Request (`App` → `Diag` → `CanTp` → CAN)
```text
App (Prio 5, 300ms)      Diag (Prio 7)          CanTp (Prio 10)        TWAI ISR (Core 1, L2)
       |                       |                       |                         |
  EngineDiag_GetChData()       |                       |                         |
  -> Diag_ReqDid(did) -------->| (ulTaskNotifyGive)    |                         |
                               |-- Kwp_RequestData()   |                         |
                               |-- Kwp_ReadData()      |                         |
                               |   -> VwTp_Send() ---->| (CAN_EVT_TX_REQ)        |
                               |                       |-- VwTp_ProcessEvents()  |
                               |                       |-- Can_Write() --------->| [CAN TX]
                               |                       |                         |
                               |                       |<---- CAN_EVT_RX --------| [CAN RX]
                               |                       |-- Can_ProcessEvents()   |
                               |                       |-- VwTp_Receive()        |
                               |                       |-- Send 0xB_ ACK ------->| [CAN TX]
                               |<-- Kwp_Receive() -----|-- rxIndication          |
                               |-- Diag_Step()         |                         |
                               |-- EngineDiag_HandleDid() (updates cache + timestamp)
```

### RNS-E Navigation Gateway Routing (`0x6C2` → `0x6C0`)
When RNS-E sends a display PDU on channel 2 (`0x6C2`), `VwTp_ProcessEvents()` delivers it to `NavApp_Receive()`, which immediately calls `VwTp_Send(0, ...)` on channel 0 (`0x6C0`). Because `VwTp_ProcessEvents()` runs a bounded second pass whenever a callback fires, the routed CAN frame is transmitted on `0x6C0` within the **same `CanTp` wakeup** (< 0.5 ms gateway latency).

---

## 6. Concurrency & Synchronization Rules

1. **No `vTaskSuspendAll()` anywhere**: `vTaskSuspendAll()` only suspends one core on ESP32 SMP and forbids calling blocking FreeRTOS APIs (such as `Can_Write()`'s TX pool wait).
2. **Short SMP-safe spinlocks (`portMUX_TYPE`)**: Shared state crossing task boundaries (`VwTp`, `Kwp`, `DiagCore`, `EngineDiag`, `DashDiag`, `DashApp`, `NavApp`, `SysStates`) is protected with `taskENTER_CRITICAL(&mux)` / `taskEXIT_CRITICAL(&mux)`.
   - **Invariant**: Spinlocks protect **pure in-memory state copies only** and are **never** held across `Can_Write()`, `VwTp_Send()`, `VwTp_Disconnect()`, or application callbacks (`rxIndication` / `txConfirmation`), eliminating deadlock and priority-inversion risks.
3. **Lock-free ISR / Task boundaries**:
   - `Can_RxDoneCb` ↔ `CanTp_Task`: lock-free SPSC ring buffer (`canRxHead` / `canRxTail` acquire/release atomics).
   - `StalkButtons_Receive` (`CanTp`) ↔ `StalkButtons_Get` (`App`): atomic bitmask `__atomic_fetch_or` / `__atomic_exchange_n` (zero lost button presses).
4. **Rollover-safe tick arithmetic**: All elapsed-time checks (`CanTp`, `Diag`, `SysStates`, `EngineDiag`, `DashDiag`) use unsigned subtraction `(TickType_t)(now - start) >= period` so 32-bit `TickType_t` wraparound (~49.7 days at 1000 Hz) is handled safely.

---

## 7. CAN, VW TP2.0 & KWP2000 Timing Summary

| Parameter | Value | Location / Rationale |
|---|---|---|
| CAN bitrate | `500 kbps` | [`canWrapper.c`](./components/can/canWrapper.c) — A3 8P Powertrain/Cluster CAN |
| `VWTP_TICK_PERIOD_MS` | `1 ms` | [`vwtp_cfg.h`](./components/vwtp/vwtp_cfg.h) — matches 1000 Hz RTOS tick; eliminates 5 ms quantization |
| Local `T3` (`ips`) | `0x32` (`5 ms`) | [`vwtp_cfg.c`](./components/vwtp/vwtp_cfg.c) — standard VW TP2.0 (`A0 0F 8A FF 32 FF`), 3× faster RX than legacy `0x4F` (15 ms) |
| Local `T1` (`ackTimeout`) | `0x8A` (`100 ms` diag) / `0x8F` (`150 ms` dash/nav) | [`vwtp_cfg.c`](./components/vwtp/vwtp_cfg.c) — standard VW diag timeout, tolerant dash timeout |
| Peer `T3` clamp | `>= 1 ms` (+ 1 guard tick) | [`vwtp.c`](./components/vwtp/vwtp.c) — prevents violating minimum ECU inter-frame spacing |
| TP2.0 control TX priority | `ACK` / `Break` / `Params` > Data TX | [`vwtp.c`](./components/vwtp/vwtp.c) — permitted even in `VWTP_ACK` state to prevent simultaneous-traffic deadlocks |
| TP2.0 Diag keepalive (`0xA3`) | `1000 ms` idle | [`vwtp.c`](./components/vwtp/vwtp.c) — keeps ECU TP2.0 channel open while idle |
| KWP2000 `TesterPresent` (`0x3E`) | `2000 ms` idle | [`kwp.c`](./components/kwp2000/kwp.c) — keeps ECU diagnostic session active when DIS is paused or on Nav page |
| KWP2000 `0x78` (`ResponsePending`) | Refreshes 5 s wait, max 30 frames | [`kwp.c`](./components/kwp2000/kwp.c) — avoids premature timeout on slow ECU responses |
| KWP2000 `0x21` (`BusyRepeatRequest`) | `200 ms` non-blocking backoff, max 3 retries | [`kwp.c`](./components/kwp2000/kwp.c) — recovers cleanly instead of entering permanent error |

---

## 8. Core 0 Classic Bluetooth Audio (A2DP Sink / AVRCP) & PCM5102A I2S Architecture

Classic Bluetooth audio ([`components/bt_app/`](./components/bt_app/)) runs strictly on **Core 0** so audio decoding, I2S DMA interrupts, and Bluetooth controller events never contend with Core 1 CAN/VWTP/DIS timing:

| Task / ISR | Core | Priority | Stack | Responsibilities |
|---|---:|---:|---:|---|
| BT Controller & Bluedroid (`BTU`/`BTC`) | 0 | 19–23 | IDF | Classic BT BR/EDR only (`CONFIG_BTDM_CTRL_MODE_BR_EDR_ONLY=y`, BLE controller DRAM released via `esp_bt_controller_mem_release(ESP_BT_MODE_BLE)`). |
| **`BtI2STask`** + I2S0 DMA ISR | 0 | **22** (`configMAX_PRIORITIES - 3`) | 3072 B | Drains 32 KB byte ringbuffer (20 KB prefetch watermark) to PCM5102A via I2S0 Philips standard 16-bit master mode (`BCK=IO27`, `LRCK=IO26`, `DOUT=IO25`, `SCK=IO22` held LOW for internal PLL, `XSMT=IO13` soft-mute). I2S channel allocation asserts `xPortGetCoreID() == 0` so the DMA ISR binds strictly to Core 0. |
| **`BtAppTask`** | 0 | **10** | 4096 B | Serializes GAP/A2DP/AVRCP control events (AVRCP CT + TG initialized before A2DP Sink), reconfigures I2S sample rate/channels, controls `XSMT` mute/unmute, and updates shared track metadata. |

### Cross-Core Metadata Bridge & Deep Sleep Handshake
1. **Core 0 → Core 1 Metadata Bridge**: AVRCP metadata (`title`, `artist`, `album`, `playback` state, monotonic `revision`, `connected`, `hasMetadata`) is stored in `BtApp_MetadataType` guarded by a short SMP-safe `portMUX_TYPE` spinlock (`BtApp_IsMetadataAvailable()` / `BtApp_GetMetadata()`). Core 0 never calls `VwTp_Send()` or `DashApp_Print()`.
2. **DIS Integration**: Core 1's `App_Task` checks `DisEnabler_BtAudioReady()` (wrapping `BtApp_IsMetadataAvailable()`) during its 50 ms input and 300 ms display slots. The BT Audio DIS page appears automatically once AVRCP metadata is available, redraws only when `revision` changes, and cleanly clears/recovers if BT disconnects.
3. **Deep Sleep Shutdown**: On ignition-off timeout (`CAN_EVT_SHUTDOWN`), after `Can_DeInit()`, `BtApp_PrepareDeepSleep()` immediately mutes `XSMT` (`IO13 = 0`) and instructs `BtAppTask` on Core 0 to close I2S and disable Bluedroid/BT controller (bounded 500 ms wait) before `SysStates_EnterDeepSleep()`.
