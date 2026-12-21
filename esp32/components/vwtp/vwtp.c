#include "vwtp.h"
#include "vwtp_cfg.h"
#include "stddef.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#ifdef VWTP_DET
#include "esp_log.h"
#endif

#ifdef TEST
#define VWTP_LOCK()   do {} while (0)
#define VWTP_UNLOCK() do {} while (0)
#else
static portMUX_TYPE vwtpMux = portMUX_INITIALIZER_UNLOCKED;
#define VWTP_LOCK()   taskENTER_CRITICAL(&vwtpMux)
#define VWTP_UNLOCK() taskEXIT_CRITICAL(&vwtpMux)
#endif

#define VWTP_CHANNEL_COUNT ((uint8_t)(sizeof(vwtp_channels) / sizeof(vwtp_channels[0])))

static uint16_t VwTp_DecodeTimeoutTicks(uint8_t encoded);
static uint8_t VwTp_GetChannelIndex(const VwTp_ChannelType * const chPtr);
static void VwTp_ArmTxDelay(VwTp_ChannelType * const chPtr);
static void VwTp_HandleTx(VwTp_ChannelType * const chPtr);
static void VwTp_HandleTxTimeout(VwTp_ChannelType * const chPtr);
static void VwTp_HandleRx(VwTp_ChannelType * chPtr, uint8_t dlc, uint8_t * dataPtr);
static void VwTp_HandleRxTimeout(VwTp_ChannelType * const chPtr);
static void VwTp_HandleConnect(VwTp_ChannelType * chPtr, uint8_t * dataPtr);
static uint8_t VwTp_HandleCallbacks(VwTp_ChannelType * const chPtr);
#if (0 != CONFIG_VWTP_NAV_ROUTING)
static void VwTp_HandleRxPendingAck(VwTp_ChannelType * const chPtr);
static void VwTp_sendAckNotReady(VwTp_ChannelType * const chPtr);
#endif //CONFIG_VWTP_NAV_ROUTING
static void VwTp_sendTpParams(VwTp_ChannelType * const chPtr, uint8_t response);
static void VwTp_AckRxFrame(VwTp_ChannelType * const chPtr);
static void VwTp_sendClose(VwTp_ChannelType * const chPtr);
static void VwTp_sendAck(VwTp_ChannelType * const chPtr);
static void VwTp_sendBreak(VwTp_ChannelType * const chPtr);
static void VwTp_sendKeepalive(VwTp_ChannelType * const chPtr);

static uint8_t VwTp_GetChannelIndex(const VwTp_ChannelType * const chPtr)
{
    return (uint8_t)(chPtr - &vwtp_channels[0]);
}

void VwTp_Init(void)
{
    uint8_t i = 0;
    for (i = 0; i < VWTP_CHANNEL_COUNT; i++)
    {
        vwtp_channels[i].txState = VWTP_CONNECT;
        vwtp_channels[i].rxState = VWTP_CONNECT;
        vwtp_channels[i].seqCntRx = 0xFu; // 0 is expected in the first frame
        vwtp_channels[i].txTimeout = 0u;
        vwtp_channels[i].rxTimeout = 0u;
        vwtp_channels[i].idleTicks = 0u;
        vwtp_channels[i].txDelayTicks = 0u;
        vwtp_channels[i].peerIpsTicks = 0u;
        vwtp_channels[i].peerBlockSize = vwtp_channels[i].cfg.blockSize;
        vwtp_channels[i].peerAckTimeout = vwtp_channels[i].cfg.ackTimeout;
        vwtp_channels[i].txBlockCnt = 0u;
        vwtp_channels[i].txRetryCnt = 0u;
        vwtp_channels[i].txAckOffset = 0u;
        vwtp_channels[i].txFlags.ack = 0u;
        vwtp_channels[i].txFlags.params = 0u;
        vwtp_channels[i].txFlags.brk = 0u;
        vwtp_channels[i].txFlags.keepalive = 0u;
        VWTP_UPDATE_RX_FILTER(i, vwtp_channels[i].cfg.rxId);
    }
}

VwTp_ReturnType VwTp_Connect(uint8_t ecuId)
{
    uint8_t i = 0;
    uint8_t msg[7];
    VwTp_ChannelType * chPtr = NULL;
    VwTp_ReturnType retVal = VWTP_ERR;
    uint16_t txId = 0u;
    uint8_t foundIdx = 0u;
    uint8_t canConnect = 0u;

    VWTP_LOCK();
    for (i = 0; i < VWTP_CHANNEL_COUNT; i++)
    {
        if (0x200u == vwtp_channels[i].cfg.txId)
        {
            chPtr = &vwtp_channels[i];
            if (chPtr->txState == VWTP_CONNECT)
            {
                /* Arm RX ID & ISR filter BEFORE transmitting so a fast 0xD0 reply cannot race */
                chPtr->cfg.rxId = (uint16_t)(0x200u | ecuId);
                txId = chPtr->cfg.txId;
                foundIdx = i;
                canConnect = 1u;
            }
            break;
        }
    }
    VWTP_UNLOCK();

    if (0u != canConnect)
    {
        VWTP_UPDATE_RX_FILTER(foundIdx, (uint16_t)(0x200u | ecuId));
        msg[0] = ecuId;
        msg[1] = 0xC0u; // connect
        msg[2] = 0x00u; // rxId (lsb)
        msg[3] = 0x10u; // invalid rxId (msb)
        msg[4] = 0x00u; // txId (lsb)
        msg[5] = 0x03u; // valid txId (msb) 0x300
        msg[6] = 0x01u; // app = kwp2000
        if (CAN_OK == VWTP_SENDMESSAGE(txId, sizeof(msg), msg))
        {
            retVal = VWTP_OK;
        }
        else
        {
            VWTP_LOCK();
            if (chPtr->txState == VWTP_CONNECT)
            {
                chPtr->cfg.rxId = 0u;
            }
            VWTP_UNLOCK();
            VWTP_UPDATE_RX_FILTER(foundIdx, 0u);
        }
    }
    return retVal;
}

static uint16_t VwTp_DecodeTimeoutTicks(uint8_t encoded)
{
    const uint16_t value = (uint16_t)(encoded & 0x3Fu);
    const uint8_t scale = encoded & 0xC0u;
    uint32_t timeoutMs = 0u;

    if (0x00u == scale)
    {
        timeoutMs = ((uint32_t)value + 9u) / 10u; // 0.1 ms unit, round up before tick conversion
    }
    else if (0x40u == scale)
    {
        timeoutMs = (uint32_t)value; // 1 ms unit
    }
    else if (0x80u == scale)
    {
        timeoutMs = (uint32_t)value * 10u; // 10 ms unit
    }
    else
    {
        timeoutMs = (uint32_t)value * 100u; // 100 ms unit
    }

    return (uint16_t)((timeoutMs + (VWTP_TICK_PERIOD_MS - 1u)) / VWTP_TICK_PERIOD_MS);
}

static void VwTp_ArmTxDelay(VwTp_ChannelType * const chPtr)
{
    if (chPtr->peerIpsTicks > 0u)
    {
        // Add 1 guard tick so the elapsed gap is always >= negotiated T3
        chPtr->txDelayTicks = (uint16_t)(chPtr->peerIpsTicks + 1u);
    }
}

static void VwTp_HandleTxTimeout(VwTp_ChannelType * const chPtr)
{
    uint8_t closeChannel = 0u;
    #ifdef VWTP_DET
    uint8_t logTimeout = 0u;
    uint16_t logTxId = 0u;
    uint8_t logSeq = 0u;
    #endif

    VWTP_LOCK();
    if (VWTP_ACK == chPtr->txState)
    {
        const uint16_t localAckTicks = VwTp_DecodeTimeoutTicks(chPtr->cfg.ackTimeout);
        const uint16_t peerAckTicks = VwTp_DecodeTimeoutTicks(chPtr->peerAckTimeout);
        const uint16_t ackTicks = (peerAckTicks > localAckTicks) ? peerAckTicks : localAckTicks;

        if (chPtr->txTimeout >= ackTicks)
        {
            #ifdef VWTP_DET
            logTimeout = 1u;
            logTxId = chPtr->cfg.txId;
            logSeq = chPtr->seqCntTx;
            #endif
            chPtr->txBlockCnt = 0u;
            if (chPtr->txSize > 0u)
            {
                chPtr->txOffset = chPtr->txAckOffset;
                chPtr->seqCntTx = chPtr->ackSeqCntTx; // set back the seq cntr
                chPtr->txState = VWTP_WAIT;
            }
            else
            {
                chPtr->txOffset = 0u;
                chPtr->txAckOffset = 0u;
                chPtr->txState = VWTP_IDLE;
            }
            chPtr->txRetryCnt++;
            closeChannel = (chPtr->txRetryCnt > VWTP_MAX_TX_RETRIES) ? 1u : 0u;
            chPtr->txTimeout = 0u;
        }
        else
        {
            // waiting for ACK
            chPtr->txTimeout++;
        }
    }
    else
    {
        // Normal communication
        chPtr->txTimeout = 0u;
    }
    VWTP_UNLOCK();

    #ifdef VWTP_DET
    if (0u != logTimeout)
    {
        ESP_LOGI("VWTP", "Timeout, resend: id: %x , seq: %x", logTxId, logSeq);
    }
    #endif
    if (0u != closeChannel)
    {
        // Peer stopped acknowledging: tear down the channel and notify the app
        VwTp_sendClose(chPtr);
    }
}

void VwTp_ProcessEvents(void)
{
    uint8_t pass = 0u;
    for (pass = 0u; pass < 2u; pass++)
    {
        uint8_t cbFired = 0u;
        for (uint8_t chId = 0u; chId < VWTP_CHANNEL_COUNT; chId++)
        {
            VwTp_ChannelType * const chPtr = &vwtp_channels[chId];
            #if (0 != CONFIG_VWTP_NAV_ROUTING)
            VwTp_HandleRxPendingAck(chPtr); // Set ack ready if app finished already
            #endif //CONFIG_VWTP_NAV_ROUTING
            VwTp_HandleTx(chPtr);
            cbFired |= VwTp_HandleCallbacks(chPtr);
        }
        if (0u == cbFired)
        {
            break;
        }
    }
}

void VwTp_Tick(uint16_t elapsedTicks)
{
    #if (1 == CONFIG_BENCH_TEST_MODE)
    static uint16_t benchIgnTicks = 0u;
    const uint8_t ignition[4] = {7u, 0x20u, 0u, 0u};
    #endif

    if (0u == elapsedTicks)
    {
        elapsedTicks = 1u;
    }

    for (uint16_t t = 0u; t < elapsedTicks; t++)
    {
        for (uint8_t chId = 0u; chId < VWTP_CHANNEL_COUNT; chId++)
        {
            VwTp_ChannelType * const chPtr = &vwtp_channels[chId];
            VWTP_LOCK();
            if (chPtr->txDelayTicks > 0u)
            {
                chPtr->txDelayTicks--;
            }
            if ((VWTP_DIAG == chPtr->cfg.mode) &&
                (VWTP_IDLE == chPtr->txState) &&
                (VWTP_IDLE == chPtr->rxState))
            {
                if (chPtr->idleTicks >= VWTP_KEEPALIVE_TICKS)
                {
                    chPtr->txFlags.keepalive = 1u;
                    chPtr->idleTicks = 0u;
                }
                else
                {
                    chPtr->idleTicks++;
                }
            }
            else
            {
                chPtr->idleTicks = 0u;
            }
            VWTP_UNLOCK();

            VwTp_HandleTxTimeout(chPtr);
            VwTp_HandleRxTimeout(chPtr);
        }

        #if (1 == CONFIG_BENCH_TEST_MODE)
        benchIgnTicks++;
        if (benchIgnTicks >= VWTP_BENCH_IGN_TICKS)
        {
            (void)VWTP_SENDMESSAGE(0x575u, sizeof(ignition), (uint8_t *)ignition);
            benchIgnTicks = 0u;
        }
        #endif
    }

    VwTp_ProcessEvents();
}

void VwTp_Cyclic(void *pvParameters)
{
    (void)pvParameters;
    VwTp_Tick(1u);
}

VwTp_ReturnType VwTp_Send(uint8_t chId, uint8_t * buffer, uint16_t len)
{
    VwTp_ChannelType * chPtr = NULL;
    VwTp_ReturnType retVal = VWTP_ERR;
    uint16_t i = 0;
    if (chId < VWTP_CHANNEL_COUNT)
    {
        chPtr = &vwtp_channels[chId];
        VWTP_LOCK();
        if ((chPtr->txState == VWTP_IDLE) && (sizeof(chPtr->txBuffer) >= len))
        {
            chPtr->txSize = len;
            chPtr->txOffset = 0u;
            chPtr->txAckOffset = 0u;
            chPtr->txBlockCnt = 0u;
            chPtr->txRetryCnt = 0u;
            chPtr->idleTicks = 0u;
            chPtr->txFlags.keepalive = 0u; /* Keep-alive is substituted by data frame */
            for (i = 0; i < len; i++)
            {
                chPtr->txBuffer[i] = buffer[i];
            }
            chPtr->txState = VWTP_WAIT;
            retVal = VWTP_OK;
        }
        else if ((chPtr->txState == VWTP_CONNECT) && (chPtr->cfg.mode != VWTP_DIAG))
        {
            // Try to open channel
            chPtr->txFlags.params = VWTP_TPPARAMS_REQUEST;
            chPtr->rxState = VWTP_IDLE;
            retVal = VWTP_PENDING;
        }
        else
        {
            // Do nothing, return error
        }
        VWTP_UNLOCK();

        if ((VWTP_OK == retVal) || (VWTP_PENDING == retVal))
        {
            VWTP_NOTIFY_TX();
        }
    }
    return retVal;
}

void VwTp_Receive(uint16_t canId, uint8_t dlc, uint8_t * dataPtr)
{
    uint8_t i = 0;
    VwTp_ChannelType * chPtr = NULL;
    uint8_t isDiagConnect = 0u;

    VWTP_LOCK();
    for (i = 0; i < VWTP_CHANNEL_COUNT; i++)
    {
        if (canId == vwtp_channels[i].cfg.rxId)
        {
            chPtr = &vwtp_channels[i];
            if ((chPtr->rxState == VWTP_CONNECT) && (chPtr->cfg.mode == VWTP_DIAG))
            {
                isDiagConnect = 1u;
            }
            break;
        }
    }
    VWTP_UNLOCK();

    if (NULL != chPtr)
    {
        if (0u != isDiagConnect)
        {
            VwTp_HandleConnect(chPtr, dataPtr);
        }
        else
        {
            VwTp_HandleRx(chPtr, dlc, dataPtr);
        }
    }
}

static void VwTp_HandleRxTimeout(VwTp_ChannelType * const chPtr)
{
    VWTP_LOCK();
    if (VWTP_WAIT == chPtr->rxState)
    {
        if (VWTP_RX_TIMEOUT_TICKS <= chPtr->rxTimeout)
        {
            chPtr->txFlags.brk = 1u;
            chPtr->rxState = VWTP_IDLE;
            chPtr->seqCntRx = chPtr->ackSeqCntRx;
            chPtr->rxTimeout = 0u;
        }
        else
        {
            chPtr->rxTimeout++;
        }
    }
    else
    {
        chPtr->rxTimeout = 0u;
    }
    VWTP_UNLOCK();
}

#if (0 != CONFIG_VWTP_NAV_ROUTING)
static void VwTp_HandleRxPendingAck(VwTp_ChannelType * const chPtr)
{
    uint8_t isAckPending = 0u;
    uint8_t (*appStatusFn)(void) = NULL;

    VWTP_LOCK();
    if (VWTP_ACK == chPtr->rxState)
    {
        isAckPending = 1u;
        appStatusFn = chPtr->cfg.appStatus;
    }
    VWTP_UNLOCK();

    if ((0u != isAckPending) && (NULL != appStatusFn))
    {
        if (VWTP_OK == appStatusFn())
        {
            VWTP_LOCK();
            if (VWTP_ACK == chPtr->rxState)
            {
                chPtr->txFlags.ack = VWTP_TXTASK_ACK_READY;
            }
            VWTP_UNLOCK();
        }
    }
}
#endif //CONFIG_VWTP_NAV_ROUTING

void VwTp_Disconnect(uint8_t chId)
{
    VwTp_ChannelType * chPtr = NULL;
    if (chId < VWTP_CHANNEL_COUNT)
    {
        chPtr = &vwtp_channels[chId];
        VwTp_sendClose(chPtr);
    }
}

static void VwTp_AckRxFrame(VwTp_ChannelType * const chPtr)
{
    // Arm the ack flag after a frame was received: ACK + rxIndication, or RCRRP when
    // the application (nav routing) is not ready to deliver yet.
    #if (0 != CONFIG_VWTP_NAV_ROUTING)
    if (NULL != chPtr->cfg.appStatus)
    {
        chPtr->txFlags.ack = (VWTP_OK == chPtr->cfg.appStatus())
                                ? VWTP_TXTASK_ACK_READY
                                : VWTP_TXTASK_ACK_NOTREADY; // RCRRP
        return;
    }
    #endif //CONFIG_VWTP_NAV_ROUTING
    chPtr->txFlags.ack = VWTP_TXTASK_ACK_READY; // Ack + rxIndication
}

static void VwTp_HandleConnect(VwTp_ChannelType * chPtr, uint8_t * dataPtr)
{
    uint16_t rxAddr;
    uint16_t txAddr;

    // Connection response
    if ((0x00u == dataPtr[0]) && (0xD0u == dataPtr[1]) && (0u == (dataPtr[3] & 0xF0u)) && (0u == (dataPtr[5] & 0xF0u)))
    {
        rxAddr = (uint16_t)(dataPtr[2] | ((uint16_t)dataPtr[3] << 8u));
        txAddr = (uint16_t)(dataPtr[4] | ((uint16_t)dataPtr[5] << 8u));
        // Validate the negotiated IDs: valid CAN ID range, and they must differ
        if (((rxAddr > 0u) && (rxAddr <= 0x7FFu)) && ((txAddr > 0u) && (txAddr <= 0x7FFu)) && (rxAddr != txAddr))
        {
            const uint8_t chIdx = VwTp_GetChannelIndex(chPtr);
            VWTP_LOCK();
            chPtr->cfg.rxId = rxAddr;
            chPtr->cfg.txId = txAddr;
            chPtr->rxState = VWTP_IDLE;
            chPtr->txState = VWTP_IDLE;
            chPtr->txDelayTicks = 0u;
            chPtr->peerIpsTicks = 0u;
            chPtr->peerBlockSize = chPtr->cfg.blockSize;
            chPtr->peerAckTimeout = chPtr->cfg.ackTimeout;
            chPtr->txBlockCnt = 0u;
            chPtr->txRetryCnt = 0u;
            chPtr->txAckOffset = 0u;
            chPtr->idleTicks = 0u;
            chPtr->txFlags.params = VWTP_TPPARAMS_REQUEST;
            VWTP_UNLOCK();
            VWTP_UPDATE_RX_FILTER(chIdx, rxAddr);
        }
    }
}

static void VwTp_HandleRx(VwTp_ChannelType * chPtr, uint8_t dlc, uint8_t * dataPtr)
{
    uint8_t i = 0;

    VWTP_LOCK();
    chPtr->idleTicks = 0u;
    VWTP_UNLOCK();

    if ((0xA3u == dataPtr[0]) || (0xA0u == dataPtr[0]))
    {
        // Connection init or alive check
        VWTP_LOCK();
        if (chPtr->txState == VWTP_CONNECT)
        {
            chPtr->txState = VWTP_IDLE;
        }
        chPtr->txFlags.params = VWTP_TPPARAMS_RESPONSE;
        VWTP_UNLOCK();
    }
    else if (0xA1u == dataPtr[0])
    {
        // Connection initialized or response to alive check
        VWTP_LOCK();
        if (dlc >= 6u)
        {
            if ((dataPtr[1] >= 1u) && (dataPtr[1] <= 15u))
            {
                chPtr->peerBlockSize = dataPtr[1];
            }
            if (0xFFu != dataPtr[2])
            {
                chPtr->peerAckTimeout = dataPtr[2];
            }
            if (0xFFu != dataPtr[4])
            {
                uint16_t decodedIps = VwTp_DecodeTimeoutTicks(dataPtr[4]);
                /* Clamp T3 inter-frame spacing to >= 1.0 ms per VW TP2.0 guidance */
                if (0u == decodedIps)
                {
                    decodedIps = 1u;
                }
                chPtr->peerIpsTicks = decodedIps;
            }
        }
        if ((chPtr->txState == VWTP_IDLE) || (chPtr->txState == VWTP_CONNECT))
        {
            chPtr->txState = VWTP_FINISHED; // notify app
        }
        VWTP_UNLOCK();
    }
    else if (0x10u == (dataPtr[0] & 0xF0u))
    {
        uint8_t closeChannel = 0u;
        VWTP_LOCK();
        if ((dataPtr[0] & 0x0Fu) == ((chPtr->seqCntRx + 1u) & 0x0Fu))
        {
            // seq cnt OK
            chPtr->seqCntRx = (dataPtr[0] & 0x0Fu);
            chPtr->rxTimeout = 0u;
            // last frame or single frame
            if (VWTP_IDLE == chPtr->rxState)
            {
                // single frame received (dlc <= 8, so it always fits into the rx buffer)
                chPtr->rxSize = (uint16_t)(dlc - 1u);
                for (i = 0; i < chPtr->rxSize; i++)
                {
                    chPtr->rxBuffer[i] = dataPtr[i + 1u];
                }
                VwTp_AckRxFrame(chPtr); // Ack + rxIndication
                chPtr->rxState = VWTP_ACK;
            }
            else if (VWTP_WAIT == chPtr->rxState)
            {
                // last frame received, guard against rx buffer overflow first
                if ((uint16_t)(sizeof(chPtr->rxBuffer) - chPtr->rxSize) < (uint16_t)(dlc - 1u))
                {
                    closeChannel = 1u;
                }
                else
                {
                    for (i = 0; i < (dlc - 1u); i++)
                    {
                        chPtr->rxBuffer[chPtr->rxSize + i] = dataPtr[i + 1u];
                    }
                    chPtr->rxSize += (uint16_t)(dlc - 1u);
                    VwTp_AckRxFrame(chPtr); // Ack + rxIndication
                    chPtr->rxState = VWTP_ACK;
                }
            }
            else
            {
                // received single/last data frame while not expected
                #ifdef VWTP_DET
                ESP_LOGE("VWTP", "Not expected s/l data frame, id %x, seq %x", chPtr->cfg.rxId, dataPtr[0]);
                #endif
                closeChannel = 1u;
            }
        }
        else if (((uint8_t)(dataPtr[0] & 0x0Fu) == (chPtr->seqCntRx & 0x0Fu)) &&
                 ((VWTP_ACK == chPtr->rxState) || (VWTP_FINISHED == chPtr->rxState)))
        {
            // Duplicate of the frame we already received and acked/answered with not-ready:
            // re-send its ACK without delivering it again (§1.3 point 4)
            VwTp_AckRxFrame(chPtr);
        }
        else
        {
            // Wrong sequence number received
            #ifdef VWTP_DET
            ESP_LOGE("VWTP", "sl wrong seq num %x, id %x", (uint8_t)(dataPtr[0] & 0x0Fu), chPtr->cfg.rxId);
            #endif
            if (VWTP_IDLE == chPtr->rxState)
            {
                chPtr->seqCntRx = (uint8_t)((dataPtr[0] - 1u) & 0x0Fu); // resync
                VwTp_AckRxFrame(chPtr); // re-ack the last good frame in case our ack was lost
            }
        }
        VWTP_UNLOCK();
        if (0u != closeChannel)
        {
            VwTp_sendClose(chPtr);
        }
    }
    else if ((0x20u == (dataPtr[0] & 0xF0u)) || (0u == (dataPtr[0] & 0xF0u)))
    {
        uint8_t closeChannel = 0u;
        VWTP_LOCK();
        if ((VWTP_IDLE == chPtr->rxState) || (VWTP_WAIT == chPtr->rxState))
        {
            if ((uint16_t)(sizeof(chPtr->rxBuffer) - chPtr->rxSize) < (uint16_t)(dlc - 1u))
            {
                closeChannel = 1u;
            }
            else if ((dataPtr[0] & 0x0Fu) == ((chPtr->seqCntRx + 1u) & 0x0Fu))
            {
                chPtr->seqCntRx = (dataPtr[0] & 0x0Fu);
                chPtr->rxTimeout = 0u;
                chPtr->rxState = VWTP_WAIT; // more data expected
                for (i = 0; i < (dlc - 1u); i++)
                {
                    chPtr->rxBuffer[chPtr->rxSize + i] = dataPtr[i + 1u];
                }
                chPtr->rxSize += (uint16_t)(dlc - 1u);
                if (0u == (dataPtr[0] & 0xF0u))
                {
                    VwTp_AckRxFrame(chPtr); // Ack + rxIndication
                }
            }
            else
            {
                // Wrong sequence number received
                #ifdef VWTP_DET
                ESP_LOGE("VWTP", "fc wrong seq num");
                #endif
            }
        }
        else if (((uint8_t)(dataPtr[0] & 0x0Fu) == (chPtr->seqCntRx & 0x0Fu)) &&
                 ((VWTP_ACK == chPtr->rxState) || (VWTP_FINISHED == chPtr->rxState)))
        {
            // Duplicate of the frame we already received and acked/answered with not-ready:
            // re-send its ACK without delivering it again (§1.3 point 4)
            VwTp_AckRxFrame(chPtr);
        }
        else
        {
            // Not expected first or consecutive data frame received
            #ifdef VWTP_DET
            ESP_LOGE("VWTP", "Not expected f/c data frame, id %x, seq %x", chPtr->cfg.rxId, dataPtr[0]);
            #endif
            closeChannel = 1u;
        }
        VWTP_UNLOCK();
        if (0u != closeChannel)
        {
            VwTp_sendClose(chPtr);
        }
    }
    else if ((0xB0u == (dataPtr[0] & 0xF0u)) || (0x90u == (dataPtr[0] & 0xF0u)))
    {
        const uint8_t pciType = (uint8_t)(dataPtr[0] & 0xF0u);
        uint8_t closeChannel = 0u;

        VWTP_LOCK();
        if (VWTP_ACK == chPtr->txState)
        {
            const uint8_t ackSeq = (uint8_t)(dataPtr[0] & 0x0Fu);
            const uint8_t expectedNextSeq = (uint8_t)((chPtr->seqCntTx + 1u) & 0x0Fu);
            const uint16_t waitTicks = (uint16_t)((100u + VWTP_TICK_PERIOD_MS - 1u) /
                                                  VWTP_TICK_PERIOD_MS);

            if (ackSeq == expectedNextSeq)
            {
                chPtr->txTimeout = 0u;
                chPtr->txBlockCnt = 0u;
                chPtr->txRetryCnt = 0u;
                chPtr->seqCntTx = ackSeq;
                chPtr->ackSeqCntTx = ackSeq;
                if ((chPtr->txSize >= chPtr->txOffset) && ((chPtr->txSize - chPtr->txOffset) >= 8u))
                {
                    chPtr->txOffset += 7u;
                    chPtr->txAckOffset = chPtr->txOffset;
                    if (0x90u == pciType)
                    {
                        // ACK (Not Ready): wait T_WAIT (100 ms) before next frame
                        chPtr->txDelayTicks = waitTicks;
                    }
                    chPtr->txState = VWTP_WAIT;
                }
                else
                {
                    chPtr->txSize = 0u;
                    chPtr->txOffset = 0u;
                    chPtr->txAckOffset = 0u;
                    chPtr->txState = VWTP_FINISHED; // txConfirmation
                }
            }
            else
            {
                const uint8_t framesBack = (uint8_t)((chPtr->seqCntTx - ackSeq) & 0x0Fu);

                if (framesBack <= chPtr->txBlockCnt)
                {
                    if (chPtr->txRetryCnt >= VWTP_MAX_TX_RETRIES)
                    {
                        closeChannel = 1u;
                    }
                    else
                    {
                        const uint16_t rewindBytes = (uint16_t)framesBack * 7u;

                        chPtr->txRetryCnt++;
                        chPtr->txTimeout = 0u;
                        chPtr->txBlockCnt = 0u;
                        chPtr->seqCntTx = ackSeq;
                        chPtr->ackSeqCntTx = ackSeq;
                        chPtr->txOffset = (rewindBytes <= chPtr->txOffset)
                                              ? (uint16_t)(chPtr->txOffset - rewindBytes)
                                              : 0u;
                        chPtr->txAckOffset = chPtr->txOffset;
                        if (0x90u == pciType)
                        {
                            // ACK (Not Ready): wait T_WAIT (100 ms) before replay
                            chPtr->txDelayTicks = waitTicks;
                        }
                        else if (chPtr->peerIpsTicks > 0u)
                        {
                            VwTp_ArmTxDelay(chPtr);
                        }
                        else
                        {
                            chPtr->txDelayTicks = (uint16_t)((20u + VWTP_TICK_PERIOD_MS - 1u) /
                                                             VWTP_TICK_PERIOD_MS); // 20 ms fallback backoff
                        }
                        chPtr->txState = (chPtr->txSize > 0u) ? VWTP_WAIT : VWTP_IDLE;
                    }
                }
            }
        }
        else
        {
            // Some ECUs reply 0x93 to 0xA3 keepalive while idle; otherwise ignore unexpected ACK
            #ifdef VWTP_DET
            if (0x93u != dataPtr[0])
            {
                ESP_LOGE("VWTP", (0x90u == pciType) ? "Not expected ACK (Not Ready)" : "Not expected ACK");
            }
            #endif
        }
        VWTP_UNLOCK();
        if (0u != closeChannel)
        {
            VwTp_sendClose(chPtr);
        }
    }
    else if (0xA8u == dataPtr[0])
    {
        // Connection was terminated
        uint8_t shouldClose = 0u;
        VWTP_LOCK();
        if (VWTP_CONNECT != chPtr->txState)
        {
            shouldClose = 1u;
        }
        VWTP_UNLOCK();
        if (0u != shouldClose)
        {
            VwTp_sendClose(chPtr);
        }
    }
    else if (0xA4u == dataPtr[0])
    {
        // Break
        #ifdef VWTP_DET
        ESP_LOGI("VWTP", "Break");
        #endif
        VWTP_LOCK();
        if ((VWTP_WAIT == chPtr->txState) || (VWTP_ACK == chPtr->txState))
        {
            // Resend
            chPtr->txTimeout = 0u;
            chPtr->txBlockCnt = 0u;
            if (chPtr->txSize > 0u)
            {
                chPtr->txOffset = chPtr->txAckOffset;
                chPtr->seqCntTx = chPtr->ackSeqCntTx;
                chPtr->txState = VWTP_WAIT;
            }
            else
            {
                chPtr->txOffset = 0u;
                chPtr->txAckOffset = 0u;
                chPtr->txState = VWTP_IDLE;
            }
        }
        VWTP_UNLOCK();
    }
    else
    {
        // error case
        VwTp_sendClose(chPtr);
    }
}

static void VwTp_sendAck(VwTp_ChannelType * const chPtr)
{
    uint8_t msg[1];
    uint16_t txId;
    uint8_t rxSeq;

    VWTP_LOCK();
    txId = chPtr->cfg.txId;
    rxSeq = chPtr->seqCntRx;
    VWTP_UNLOCK();

    msg[0] = (uint8_t)(0xB0u | ((rxSeq + 1u) & 0x0Fu)); // ack, ready
    if (CAN_OK == VWTP_SENDMESSAGE(txId, sizeof(msg), msg))
    {
        VWTP_LOCK();
        VwTp_ArmTxDelay(chPtr);
        chPtr->ackSeqCntRx = rxSeq;
        chPtr->txFlags.ack = 0u;
        chPtr->idleTicks = 0u;
        if (VWTP_ACK == chPtr->rxState)
        {
            // reset states to receive the next msg
            chPtr->rxState = VWTP_FINISHED;
        }
        VWTP_UNLOCK();
    }
}

#if (0 != CONFIG_VWTP_NAV_ROUTING)
static void VwTp_sendAckNotReady(VwTp_ChannelType * const chPtr)
{
    uint8_t msg[1];
    uint16_t txId;
    uint8_t rxSeq;

    VWTP_LOCK();
    txId = chPtr->cfg.txId;
    rxSeq = chPtr->seqCntRx;
    VWTP_UNLOCK();

    msg[0] = (uint8_t)(0x90u | ((rxSeq + 1u) & 0x0Fu)); // ack, not ready
    if (CAN_OK == VWTP_SENDMESSAGE(txId, sizeof(msg), msg))
    {
        VWTP_LOCK();
        VwTp_ArmTxDelay(chPtr);
        chPtr->txFlags.ack = 0u;
        chPtr->idleTicks = 0u;
        // leave RX state in ACK, we need to send another ack to continue
        VWTP_UNLOCK();
    }
}
#endif //CONFIG_VWTP_NAV_ROUTING

static void VwTp_sendClose(VwTp_ChannelType * const chPtr)
{
    uint8_t tpClose[1] = {0xA8u};
    const uint8_t chIdx = VwTp_GetChannelIndex(chPtr);
    uint16_t closeTxId;
    uint8_t isDiag;

    VWTP_LOCK();
    closeTxId = chPtr->cfg.txId;
    isDiag = (VWTP_DIAG == chPtr->cfg.mode) ? 1u : 0u;
    chPtr->seqCntTx = 0u;
    chPtr->ackSeqCntTx = 0u;
    chPtr->seqCntRx = 0xFu;
    chPtr->ackSeqCntRx = 0u;
    chPtr->rxSize = 0u;
    chPtr->txSize = 0u;
    chPtr->txOffset = 0u;
    chPtr->txAckOffset = 0u;
    chPtr->txBlockCnt = 0u;
    chPtr->txRetryCnt = 0u;
    chPtr->txTimeout = 0u;
    chPtr->rxTimeout = 0u;
    chPtr->idleTicks = 0u;
    chPtr->txDelayTicks = 0u;
    chPtr->peerIpsTicks = 0u;
    chPtr->peerBlockSize = chPtr->cfg.blockSize;
    chPtr->peerAckTimeout = chPtr->cfg.ackTimeout;
    chPtr->txFlags.ack = 0u;
    chPtr->txFlags.params = 0u;
    chPtr->txFlags.brk = 0u;
    chPtr->txFlags.keepalive = 0u;
    if (0u != isDiag)
    {
        chPtr->rxState = VWTP_CONNECT;
        chPtr->txState = VWTP_CONNECT;
        chPtr->cfg.txId = 0x200u;
        chPtr->cfg.rxId = 0u;
    }
    else
    {
        chPtr->rxState = VWTP_IDLE;
        chPtr->txState = VWTP_CONNECT;
    }
    VWTP_UNLOCK();

    if (0u != isDiag)
    {
        VWTP_UPDATE_RX_FILTER(chIdx, 0u);
    }
    (void)VWTP_SENDMESSAGE(closeTxId, sizeof(tpClose), tpClose);
    if (NULL != chPtr->cfg.txConfirmation)
    {
        chPtr->cfg.txConfirmation(VWTP_ERR);
    }
}

static void VwTp_sendTpParams(VwTp_ChannelType * const chPtr, uint8_t response)
{
    uint8_t tpParams[6];
    uint16_t txId;

    if (response < 2u)
    {
        VWTP_LOCK();
        txId = chPtr->cfg.txId;
        tpParams[0u] = (uint8_t)(0xA0u | response); // params req/resp
        tpParams[1u] = chPtr->cfg.blockSize; // msg num before ack
        tpParams[2u] = chPtr->cfg.ackTimeout; // T1 timing
        tpParams[3u] = 0xFFu; // T2 unused
        tpParams[4u] = chPtr->cfg.ips; // T3 inter-frame spacing
        tpParams[5u] = 0xFFu; // T4 unused
        VWTP_UNLOCK();

        if (CAN_OK == VWTP_SENDMESSAGE(txId, sizeof(tpParams), tpParams))
        {
            const uint8_t expectedParams = (uint8_t)(VWTP_TPPARAMS_REQUEST | response);
            VWTP_LOCK();
            VwTp_ArmTxDelay(chPtr);
            if (expectedParams == chPtr->txFlags.params)
            {
                chPtr->txFlags.params = 0u;
            }
            chPtr->idleTicks = 0u;
            VWTP_UNLOCK();
        }
    }
}

static void VwTp_sendBreak(VwTp_ChannelType * const chPtr)
{
    uint8_t msg[1] = {0xA4u}; // Break
    uint16_t txId;

    VWTP_LOCK();
    txId = chPtr->cfg.txId;
    VWTP_UNLOCK();

    if (CAN_OK == VWTP_SENDMESSAGE(txId, sizeof(msg), msg))
    {
        VWTP_LOCK();
        VwTp_ArmTxDelay(chPtr);
        chPtr->txFlags.brk = 0u;
        chPtr->idleTicks = 0u;
        VWTP_UNLOCK();
    }
}

static void VwTp_sendKeepalive(VwTp_ChannelType * const chPtr)
{
    uint8_t msg[1] = {0xA3u}; // Channel test (keepalive)
    uint16_t txId;

    VWTP_LOCK();
    txId = chPtr->cfg.txId;
    VWTP_UNLOCK();

    if (CAN_OK == VWTP_SENDMESSAGE(txId, sizeof(msg), msg))
    {
        VWTP_LOCK();
        VwTp_ArmTxDelay(chPtr);
        chPtr->txFlags.keepalive = 0u;
        chPtr->idleTicks = 0u;
        VWTP_UNLOCK();
    }
}

static uint8_t VwTp_HandleCallbacks(VwTp_ChannelType * const chPtr)
{
    uint8_t fired = 0u;
    uint8_t doRxCb = 0u;
    uint8_t doTxCb = 0u;
    uint16_t rxLen = 0u;

    VWTP_LOCK();
    if (VWTP_FINISHED == chPtr->rxState)
    {
        doRxCb = 1u;
        rxLen = chPtr->rxSize;
    }
    VWTP_UNLOCK();

    if (0u != doRxCb)
    {
        if (NULL != chPtr->cfg.rxIndication)
        {
            chPtr->cfg.rxIndication(chPtr->rxBuffer, rxLen);
        }
        VWTP_LOCK();
        if (VWTP_FINISHED == chPtr->rxState)
        {
            chPtr->rxSize = 0u;
            chPtr->rxState = VWTP_IDLE;
        }
        VWTP_UNLOCK();
        fired = 1u;
    }

    VWTP_LOCK();
    if (VWTP_FINISHED == chPtr->txState)
    {
        chPtr->txState = VWTP_IDLE;
        doTxCb = 1u;
    }
    VWTP_UNLOCK();

    if (0u != doTxCb)
    {
        if (NULL != chPtr->cfg.txConfirmation)
        {
            chPtr->cfg.txConfirmation(VWTP_OK);
        }
        fired = 1u;
    }
    return fired;
}

static void VwTp_HandleTx(VwTp_ChannelType * const chPtr)
{
    uint16_t tmp;
    uint8_t dlc = 0u;
    uint8_t msg[8];
    uint16_t txId = 0u;
    VwTp_StatesType txState;
    VwTp_TxTasks txFlags;
    uint16_t delayTicks;
    uint8_t isFinalOrSingle = 0u;
    uint8_t requestAck = 0u;

    VWTP_LOCK();
    delayTicks = chPtr->txDelayTicks;
    txFlags = chPtr->txFlags;
    txState = chPtr->txState;
    txId = chPtr->cfg.txId;
    if ((0u == delayTicks) && (0u == txFlags.ack) && (0u == txFlags.brk) && (0u == txFlags.params) && (VWTP_WAIT == txState))
    {
        if ((chPtr->txSize < 8u) || (((chPtr->txSize) - (chPtr->txOffset)) < 8u))
        {
            isFinalOrSingle = 1u;
            dlc = (uint8_t)(((chPtr->txSize) - (chPtr->txOffset)) + 1u);
            if (dlc != 1u)
            {
                msg[0] = (uint8_t)(0x10u | chPtr->seqCntTx); // single frame or last frame
                for (tmp = 0; tmp < (dlc - 1u); tmp++)
                {
                    msg[tmp + 1u] = chPtr->txBuffer[tmp + (chPtr->txOffset)];
                }
            }
            else
            {
                msg[0] = 0xA3u; // alive check
            }
        }
        else
        {
            uint8_t blockSize = chPtr->peerBlockSize;
            if ((blockSize < 1u) || (blockSize > 15u))
            {
                blockSize = ((chPtr->cfg.blockSize >= 1u) && (chPtr->cfg.blockSize <= 15u))
                                ? chPtr->cfg.blockSize
                                : 0x0Fu;
            }
            requestAck = ((uint8_t)(chPtr->txBlockCnt + 1u) >= blockSize) ? 1u : 0u;
            dlc = 8u;
            msg[0] = (0u != requestAck) ? (uint8_t)(0x00u | chPtr->seqCntTx) : (uint8_t)(0x20u | chPtr->seqCntTx);
            for (tmp = 0; tmp < 7u; tmp++)
            {
                msg[tmp + 1u] = chPtr->txBuffer[tmp + (chPtr->txOffset)];
            }
        }
    }
    VWTP_UNLOCK();

    if (delayTicks > 0u)
    {
        return;
    }

    /* Prioritize RX flow-control/channel-control responses so peer ACKs and keepalives never deadlock */
    if (0u != txFlags.ack)
    {
        #if (0 != CONFIG_VWTP_NAV_ROUTING)
        if (VWTP_TXTASK_ACK_READY == txFlags.ack)
        {
        #endif //CONFIG_VWTP_NAV_ROUTING
            VwTp_sendAck(chPtr);
        #if (0 != CONFIG_VWTP_NAV_ROUTING)
        }
        else
        {
            VwTp_sendAckNotReady(chPtr);
        }
        #endif //CONFIG_VWTP_NAV_ROUTING
        return;
    }
    if (0u != txFlags.brk)
    {
        VwTp_sendBreak(chPtr);
        return;
    }
    if (0u != txFlags.params)
    {
        VwTp_sendTpParams(chPtr, (uint8_t)(txFlags.params & VWTP_TPPARAMS_MASK));
        return;
    }

    if ((VWTP_WAIT == txState) && (dlc > 0u))
    {
        if (CAN_OK == VWTP_SENDMESSAGE(txId, dlc, msg))
        {
            VWTP_LOCK();
            /* Guard against a concurrent VwTp_Disconnect() having closed the channel mid-TX */
            if (VWTP_WAIT == chPtr->txState)
            {
                VwTp_ArmTxDelay(chPtr);
                chPtr->idleTicks = 0u;
                if (0u != isFinalOrSingle)
                {
                    chPtr->txState = (dlc != 1u) ? VWTP_ACK : VWTP_FINISHED;
                }
                else if (0u != requestAck)
                {
                    chPtr->txState = VWTP_ACK;
                }
                else
                {
                    chPtr->txOffset += 7u;
                    chPtr->txBlockCnt++;
                    if (chPtr->seqCntTx < 0xFu)
                    {
                        chPtr->seqCntTx++;
                    }
                    else
                    {
                        chPtr->seqCntTx = 0u;
                    }
                }
            }
            VWTP_UNLOCK();
        }
    }
    else if ((VWTP_IDLE == txState) && (0u != txFlags.keepalive))
    {
        VwTp_sendKeepalive(chPtr);
    }
    else
    {
        // No task to do
    }
}

