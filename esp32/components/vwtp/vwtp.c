#include "vwtp.h"
#include "vwtp_cfg.h"
#include "stddef.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#ifdef VWTP_DET
#include "esp_log.h"
#endif

static TaskHandle_t VwTpTaskHdl = NULL;

static uint16_t VwTp_DecodeTimeoutTicks(uint8_t encoded);
static void VwTp_ArmTxDelay(VwTp_ChannelType * const chPtr);
static void VwTp_HandleTx(VwTp_ChannelType * const chPtr);
static void VwTp_HandleTxTimeout(VwTp_ChannelType * const chPtr);
static void VwTp_HandleRx(VwTp_ChannelType * chPtr,uint8_t dlc,uint8_t * dataPtr);
static void VwTp_HandleRxTimeout(VwTp_ChannelType * const chPtr);
static void VwTp_HandleConnect(VwTp_ChannelType * chPtr,uint8_t * dataPtr);
static void VwTp_HandleCallbacks(VwTp_ChannelType * const chPtr);
#if (0 != CONFIG_VWTP_NAV_ROUTING)
static void VwTp_HandleRxPendingAck(VwTp_ChannelType * const chPtr);
static void VwTp_sendAckNotReady(VwTp_ChannelType * const chPtr);
#endif //CONFIG_VWTP_NAV_ROUTING
static void VwTp_sendTpParams(VwTp_ChannelType * const chPtr, uint8_t response);
static void VwTp_AckRxFrame(VwTp_ChannelType * const chPtr);
static void VwTp_sendClose(VwTp_ChannelType * const chPtr);
static void VwTp_sendAck(VwTp_ChannelType * const chPtr);
static void VwTp_sendBreak(VwTp_ChannelType * const chPtr);


void VwTp_Init(void)
{
    uint8_t i = 0;
    for (i = 0;i < (sizeof(vwtp_channels)/sizeof(vwtp_channels[0]));i++ )
    {
        vwtp_channels[i].txState = VWTP_CONNECT;
        vwtp_channels[i].rxState = VWTP_CONNECT;
        vwtp_channels[i].seqCntRx = 0xFu; // 0 is expected in the first frame
        vwtp_channels[i].txTimeout = 0u;
        vwtp_channels[i].rxTimeout = 0u;
        vwtp_channels[i].txDelayTicks = 0u;
        vwtp_channels[i].peerIpsTicks = 0u;
        vwtp_channels[i].peerBlockSize = vwtp_channels[i].cfg.blockSize;
        vwtp_channels[i].peerAckTimeout = vwtp_channels[i].cfg.ackTimeout;
        vwtp_channels[i].txBlockCnt = 0u;
        vwtp_channels[i].txRetryCnt = 0u;
        vwtp_channels[i].txAckOffset = 0u;
    }
    #ifndef REDFIS_SINGLE_THREAD
    xTaskCreatePinnedToCore(VwTp_Cyclic, "VwTp", 2048u, NULL, 5, &VwTpTaskHdl,1);
    #endif
}

VwTp_ReturnType VwTp_Connect(uint8_t ecuId)
{
    uint8_t i = 0;
    uint8_t msg[7];
    VwTp_ChannelType * chPtr= NULL;
    VwTp_ReturnType retVal = VWTP_ERR;
    for (i = 0;i < (sizeof(vwtp_channels)/sizeof(vwtp_channels[0]));i++ )
    {
        if (0x200u == vwtp_channels[i].cfg.txId)
        {
            chPtr = &vwtp_channels[i];
            break;
        }
    }
    if (NULL != chPtr)
    {
        if (chPtr->txState == VWTP_CONNECT)
        {
            msg[0] = ecuId;
            msg[1] = 0xC0u; // connect
            msg[2] = 0x00u; // rxId (lsb)
            msg[3] = 0x10u; // invalid rxId (msb)
            msg[4] = 0x00u; // txId (lsb)
            msg[5] = 0x03u; // valid txId (msb) 0x300
            msg[6] = 0x01u; // app = kwp2000
            if (CAN_OK == VWTP_SENDMESSAGE(chPtr->cfg.txId,sizeof(msg),msg))
            {
                retVal = VWTP_OK;
                chPtr->cfg.rxId = (0x200u | ecuId); // Preparation for response
            }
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
    if (VWTP_ACK == chPtr->txState)
    {
        const uint16_t localAckTicks = VwTp_DecodeTimeoutTicks(chPtr->cfg.ackTimeout);
        const uint16_t peerAckTicks = VwTp_DecodeTimeoutTicks(chPtr->peerAckTimeout);
        const uint16_t ackTicks = (peerAckTicks > localAckTicks) ? peerAckTicks : localAckTicks;

        if (chPtr->txTimeout >= ackTicks)
        {
            uint8_t closeChannel = 0u;
            // timeout, resend (bounded by the retry budget so a lost ACK cannot loop forever)
            #ifdef VWTP_DET
            ESP_LOGI("VWTP","Timeout, resend: id: %x , seq: %x",chPtr->cfg.txId,chPtr->seqCntTx);
            #endif
            vTaskSuspendAll(); // Critical section, interrupts enabled
            chPtr->txBlockCnt = 0u;
            if (chPtr->txSize > 0)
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
            chPtr->txTimeout = 0;
            xTaskResumeAll(); // End of critical section, interrupts enabled
            if (0u != closeChannel)
            {
                // Peer stopped acknowledging: tear down the channel and notify the app
                VwTp_sendClose(chPtr);
            }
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
        chPtr->txTimeout = 0;
    }
}

void VwTp_Cyclic(void *pvParameters)
{
    uint8_t chId = 0;
    VwTp_ChannelType * chPtr = NULL;
    #if (1 == CONFIG_BENCH_TEST_MODE)
    const uint8_t ignition [4] = {7,0x20,0,0};
    uint8_t callCounter = 0;
    #endif
    #ifndef REDFIS_SINGLE_THREAD
    while(1)
    #endif
    {
        for (chId = 0;chId < (sizeof(vwtp_channels)/sizeof(vwtp_channels[0]));chId++ )
        {
            chPtr = &vwtp_channels[chId];
            vTaskSuspendAll();
            if (chPtr->txDelayTicks > 0u)
            {
                chPtr->txDelayTicks--;
            }
            xTaskResumeAll();
            VwTp_HandleTxTimeout(chPtr);
            #if (0 != CONFIG_VWTP_NAV_ROUTING)
            VwTp_HandleRxPendingAck(chPtr); // Set ack ready if app finished already
            #endif //CONFIG_VWTP_NAV_ROUTING
            VwTp_HandleTx(chPtr);
            VwTp_HandleCallbacks(chPtr);
            VwTp_HandleRxTimeout(chPtr);
        }
        #ifndef REDFIS_SINGLE_THREAD
        vTaskDelay(VWTP_TICK_PERIOD_MS / portTICK_PERIOD_MS);
        #endif
        #if (1 == CONFIG_BENCH_TEST_MODE)
        if (callCounter >= 20)
        {
            VWTP_SENDMESSAGE(0x575, 4, (uint8_t *)ignition);
            callCounter = 0;
        }
        else 
        {
            callCounter++;
        }
        #endif
    }
}

VwTp_ReturnType VwTp_Send(uint8_t chId, uint8_t * buffer, uint16_t len)
{
    VwTp_ChannelType * chPtr = NULL;
    VwTp_ReturnType retVal = VWTP_ERR;
    uint16_t i = 0;
    if (chId < (sizeof(vwtp_channels)/sizeof(vwtp_channels[0])))
    {
        chPtr = &vwtp_channels[chId];
        vTaskSuspendAll(); // Critical section, interrupts enabled
        if ((chPtr->txState == VWTP_IDLE) && (sizeof(chPtr->txBuffer) >= len))
        {
            chPtr->txSize = len;
            chPtr->txOffset = 0u;
            chPtr->txAckOffset = 0u;
            chPtr->txBlockCnt = 0u;
            chPtr->txRetryCnt = 0u;
            for (i=0; i<len; i++)
            {
                chPtr->txBuffer[i] = buffer[i];
            }
            chPtr->txState = VWTP_WAIT;
            retVal = VWTP_OK;
        }
        else if ((chPtr->txState == VWTP_CONNECT) && (chPtr->cfg.mode != VWTP_DIAG ))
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
        xTaskResumeAll(); // End of critical section, interrupts enabled
    }
    return retVal;
}

void VwTp_Receive(uint16_t canId, uint8_t dlc, uint8_t * dataPtr)
{
    uint8_t i = 0;
    VwTp_ChannelType * chPtr= NULL;
    for (i = 0;i < (sizeof(vwtp_channels)/sizeof(vwtp_channels[0]));i++ )
    {
        if (canId == vwtp_channels[i].cfg.rxId)
        {
            chPtr = &vwtp_channels[i];
            break;
        }
    }
    if (NULL != chPtr)
    {
        if ((chPtr->rxState == VWTP_CONNECT) && (chPtr->cfg.mode == VWTP_DIAG ))
        {
            VwTp_HandleConnect(chPtr,dataPtr);
        }
        else 
        {
            VwTp_HandleRx(chPtr,dlc,dataPtr);
        }
    }
}

static void VwTp_HandleRxTimeout(VwTp_ChannelType * const chPtr)
{
    if (VWTP_WAIT == chPtr->rxState)
    {
        if(20u <= chPtr->rxTimeout)
        {
            // Send break?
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
}
#if (0 != CONFIG_VWTP_NAV_ROUTING)
static void VwTp_HandleRxPendingAck(VwTp_ChannelType * const chPtr)
{
    if (VWTP_ACK == chPtr->rxState)
    {
        // Check if app state changed 
        if (NULL != chPtr->cfg.appStatus)
        {
            if (VWTP_OK == chPtr->cfg.appStatus())
            {
                chPtr->txFlags.ack = VWTP_TXTASK_ACK_READY;
            }
        }
    }
}
#endif //CONFIG_VWTP_NAV_ROUTING
void VwTp_Disconnect(uint8_t chId)
{
    VwTp_ChannelType * chPtr = NULL;
    if (chId < (sizeof(vwtp_channels)/sizeof(vwtp_channels[0])))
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

static void VwTp_HandleConnect(VwTp_ChannelType * chPtr,uint8_t * dataPtr)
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
            vTaskSuspendAll(); // Critical section, interrupts enabled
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
        chPtr->txFlags.params = VWTP_TPPARAMS_REQUEST;
        xTaskResumeAll(); // End of critical section, interrupts enabled
        }
    }
}

static void VwTp_HandleRx(VwTp_ChannelType * chPtr,uint8_t dlc,uint8_t * dataPtr)
{
    uint8_t i = 0;
    if ((0xA3u == dataPtr[0]) || (0xA0u == dataPtr[0]))
    {
        // Connection init or alive check
        vTaskSuspendAll(); // Critical section, interrupts enabled
        if (chPtr->txState == VWTP_CONNECT)
        {
            chPtr->txState = VWTP_IDLE;
        }
        chPtr->txFlags.params = VWTP_TPPARAMS_RESPONSE;
        xTaskResumeAll(); // End of critical section, interrupts enabled
    }
    else if (0xA1u == dataPtr[0])
    {
        // Connection initialized or response to alive check
        vTaskSuspendAll(); // Critical section, interrupts enabled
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
                chPtr->peerIpsTicks = VwTp_DecodeTimeoutTicks(dataPtr[4]);
            }
        }
        if ((chPtr->txState == VWTP_IDLE) || (chPtr->txState == VWTP_CONNECT))
        {
            chPtr->txState = VWTP_FINISHED; // notify app
        }
        xTaskResumeAll(); // End of critical section, interrupts enabled
    }
    else if (0x10u == (dataPtr[0] & 0xF0u))
    {
        vTaskSuspendAll(); // Critical section, interrupts enabled
        if ((dataPtr[0] & 0x0Fu) == ((chPtr->seqCntRx + 1u) & 0x0Fu))
        {
            // seq cnt OK
            chPtr->seqCntRx = (dataPtr[0] & 0xF);
            chPtr->rxTimeout = 0u;
            //last frame or single frame
            if (VWTP_IDLE == chPtr->rxState)
            {
                //single frame received (dlc <= 8, so it always fits into the rx buffer)
                chPtr->rxSize = (dlc-1);
                for(i=0;i<chPtr->rxSize;i++)
                {
                    chPtr->rxBuffer[i] = dataPtr[i+1];
                }
                VwTp_AckRxFrame(chPtr); // Ack + rxIndication
                chPtr->rxState = VWTP_ACK;
            }
            else if (VWTP_WAIT == chPtr->rxState )
            {
                // last frame received, guard against rx buffer overflow first
                if ((uint16_t)(sizeof(chPtr->rxBuffer) - chPtr->rxSize) < (uint16_t)(dlc-1u))
                {
                    VwTp_sendClose(chPtr); // message does not fit into the rx buffer anymore
                    xTaskResumeAll();
                    return;
                }
                for(i=0;i<(dlc-1);i++)
                {
                    chPtr->rxBuffer[chPtr->rxSize + i] = dataPtr[i+1];
                }
                chPtr->rxSize += (dlc-1);
                VwTp_AckRxFrame(chPtr); // Ack + rxIndication
                chPtr->rxState = VWTP_ACK;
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
                // received single/last data frame while not expected
                #ifdef VWTP_DET
                ESP_LOGE("VWTP","Not expected s/l data frame, id %x, seq %x", chPtr->cfg.rxId, dataPtr[0]);
                #endif
                VwTp_sendClose(chPtr);
            }
        }
        else 
        {
            // Wrong sequence number received
            #ifdef VWTP_DET
            ESP_LOGE("VWTP","sl wrong seq num %x, id %x", (uint8_t)(dataPtr[0] & 0x0Fu), chPtr->cfg.rxId);
            #endif
            if (VWTP_IDLE == chPtr->rxState)
            {
                chPtr->seqCntRx = ((dataPtr[0]-1u) & 0x0Fu); // resync
                VwTp_AckRxFrame(chPtr); // re-ack the last good frame in case our ack was lost
            }
        }
        xTaskResumeAll(); // End of critical section, interrupts enabled
    }
    else if ((0x20u == (dataPtr[0] & 0xF0u)) || (0u == (dataPtr[0] & 0xF0u)))
    {
        if ((VWTP_IDLE == chPtr->rxState) || (VWTP_WAIT == chPtr->rxState ))
        {
            vTaskSuspendAll(); // Critical section, interrupts enabled
            if ((uint16_t)(sizeof(chPtr->rxBuffer) - chPtr->rxSize) < (uint16_t)(dlc-1u))
            {
                VwTp_sendClose(chPtr); // message does not fit into the rx buffer anymore
                xTaskResumeAll();
                return;
            }
            if ((dataPtr[0] & 0x0Fu) == ((chPtr->seqCntRx + 1u) & 0x0Fu))
            {
                chPtr->seqCntRx = (dataPtr[0] & 0x0Fu);
                chPtr->rxTimeout = 0u;
                chPtr->rxState = VWTP_WAIT; // more data expected
                for(i=0;i<(dlc-1);i++)
                {
                    chPtr->rxBuffer[chPtr->rxSize + i] = dataPtr[i+1];
                }
                chPtr->rxSize += (dlc-1);
                if (0 == (dataPtr[0] & 0xF0u))
                {
                    VwTp_AckRxFrame(chPtr); // Ack + rxIndication
                }
            }
            else 
            {
                // Wrong sequence number received
                #ifdef VWTP_DET
                ESP_LOGE("VWTP","fc wrong seq num");
                #endif
            }
            xTaskResumeAll(); // End of critical section, interrupts enabled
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
            //Not expected first or consecutive data frame received
            #ifdef VWTP_DET
            ESP_LOGE("VWTP","Not expected f/c data frame, id %x, seq %x", chPtr->cfg.rxId, dataPtr[0]);
            #endif
            VwTp_sendClose(chPtr);
        }
    }
    else if ((0xB0u == (dataPtr[0] & 0xF0u)) || (0x90u == (dataPtr[0] & 0xF0u)))
    {
        const uint8_t pciType = (uint8_t)(dataPtr[0] & 0xF0u);
        uint8_t closeChannel = 0u;

        vTaskSuspendAll(); // Critical section, interrupts enabled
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
            //received ack when not expected
            #ifdef VWTP_DET
            ESP_LOGE("VWTP", (0x90u == pciType) ? "Not expected ACK (Not Ready)" : "Not expected ACK");
            #endif
        }
        xTaskResumeAll(); // End of critical section, interrupts enabled
        if (0u != closeChannel)
        {
            VwTp_sendClose(chPtr);
        }
    }
    else if (0xA8u == dataPtr[0])
    {
        // Connection was terminated
        if (VWTP_CONNECT != chPtr->txState)
        {
            VwTp_sendClose(chPtr);
        }
    }
    else if (0xA4u == dataPtr[0])
    {
        // Break
        #ifdef VWTP_DET
        ESP_LOGI("VWTP","Break");
        #endif
        if ((VWTP_WAIT == chPtr->txState) || (VWTP_ACK == chPtr->txState))
        {
            // Resend
            #ifdef VWTP_DET
            ESP_LOGI("VWTP","Resend");
            #endif
            vTaskSuspendAll(); // Critical section, interrupts enabled
            chPtr->txTimeout = 0u;
            chPtr->txBlockCnt = 0u;
            if (chPtr->txSize > 0)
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
            xTaskResumeAll(); // End of critical section, interrupts enabled
        }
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
    uint8_t ackSeq;
    ackSeq = (chPtr->seqCntRx+1) & 0x0Fu;
    msg[0] = 0xB0u | ackSeq; // ack, ready
    if (CAN_OK == VWTP_SENDMESSAGE(chPtr->cfg.txId,sizeof(msg),msg))
    {
        vTaskSuspendAll(); // Critical section, interrupts enabled
        VwTp_ArmTxDelay(chPtr);
        chPtr->ackSeqCntRx = chPtr->seqCntRx;
        chPtr->txFlags.ack = 0u;
        if (VWTP_ACK == chPtr->rxState)
        {
            // reset states to receive the next msg
            chPtr->rxState = VWTP_FINISHED;
        }
        xTaskResumeAll(); // End of critical section, interrupts enabled
    }
}
#if (0 != CONFIG_VWTP_NAV_ROUTING)
static void VwTp_sendAckNotReady(VwTp_ChannelType * const chPtr)
{
    uint8_t msg[1];
    uint8_t ackSeq;
    ackSeq = (chPtr->seqCntRx+1) & 0x0Fu;
    msg[0] = 0x90u | ackSeq; // ack, not ready
    if (CAN_OK == VWTP_SENDMESSAGE(chPtr->cfg.txId,sizeof(msg),msg))
    {
        vTaskSuspendAll(); // Critical section, interrupts enabled
        VwTp_ArmTxDelay(chPtr);
        chPtr->txFlags.ack = 0u;
        // leave RX state in ACK, we need to send another ack to continue
        xTaskResumeAll(); // End of critical section, interrupts enabled
    }
}
#endif //CONFIG_VWTP_NAV_ROUTING
static void VwTp_sendClose(VwTp_ChannelType * const chPtr)
{
    uint8_t tpClose[1] = {0xA8u};
    
    vTaskSuspendAll(); // Critical section, interrupts enabled
    chPtr->seqCntTx = 0;
    chPtr->ackSeqCntTx = 0;
    chPtr->seqCntRx = 0xFu;
    chPtr->ackSeqCntRx = 0;
    chPtr->rxSize = 0;
    chPtr->txSize = 0;
    chPtr->txOffset = 0;
    chPtr->txAckOffset = 0;
    chPtr->txBlockCnt = 0;
    chPtr->txRetryCnt = 0;
    chPtr->txTimeout = 0;
    chPtr->rxTimeout = 0;
    chPtr->txDelayTicks = 0;
    chPtr->peerIpsTicks = 0;
    chPtr->peerBlockSize = chPtr->cfg.blockSize;
    chPtr->peerAckTimeout = chPtr->cfg.ackTimeout;
    chPtr->rxState = VWTP_IDLE;
    chPtr->txState = VWTP_CONNECT;
    chPtr->txFlags.ack = 0;
    chPtr->txFlags.params = 0;
    chPtr->txFlags.brk = 0;
    xTaskResumeAll(); // End of critical section, interrupts enabled
    VWTP_SENDMESSAGE(chPtr->cfg.txId,sizeof(tpClose),tpClose);
    // Reset diagnostics
    if (VWTP_DIAG == chPtr->cfg.mode)
    {
        vTaskSuspendAll(); // Critical section, interrupts enabled
        chPtr->rxState = VWTP_CONNECT;
        chPtr->txState = VWTP_CONNECT;
        chPtr->cfg.txId = 0x200u;
        chPtr->cfg.rxId = 0;
        xTaskResumeAll(); // End of critical section, interrupts enabled
    }
    if (NULL != chPtr->cfg.txConfirmation)
    {
        chPtr->cfg.txConfirmation(VWTP_ERR);
    }
}

static void VwTp_sendTpParams(VwTp_ChannelType * const chPtr, uint8_t response)
{
    uint8_t tpParams[6];
    
    if (response < 2)
    {
        tpParams[0u] = 0xA0u | response; // params resp
        tpParams[1u] = chPtr->cfg.blockSize; // msg num before ack
        tpParams[2u] = chPtr->cfg.ackTimeout; // timing
        tpParams[3u] = 0xFFu; // dummy
        tpParams[4u] = chPtr->cfg.ips; // timing2
        tpParams[5u] = 0xFFu; // dummy
        if (CAN_OK == VWTP_SENDMESSAGE(chPtr->cfg.txId,sizeof(tpParams),tpParams))
        {
            VwTp_ArmTxDelay(chPtr);
            chPtr->txFlags.params = 0;
        }
    }
}

static void VwTp_sendBreak(VwTp_ChannelType * const chPtr)
{
    uint8_t msg[1];
    
    msg[0] = 0xA4u; // Break
    if (CAN_OK == VWTP_SENDMESSAGE(chPtr->cfg.txId,sizeof(msg),msg))
    {
        VwTp_ArmTxDelay(chPtr);
        chPtr->txFlags.brk = 0;
    }
}

static void VwTp_HandleCallbacks(VwTp_ChannelType * const chPtr)
{
    
    if (chPtr->rxState == VWTP_FINISHED)
    {
        if (NULL != chPtr->cfg.rxIndication)
        {
            chPtr->cfg.rxIndication(chPtr->rxBuffer,chPtr->rxSize);
        }
        vTaskSuspendAll(); // Critical section, interrupts enabled
        chPtr->rxSize = 0u;
        chPtr->rxState = VWTP_IDLE;
        xTaskResumeAll(); // End of critical section, interrupts enabled
    }
    if (chPtr->txState == VWTP_FINISHED)
    {
        if (NULL != chPtr->cfg.txConfirmation)
        {
            chPtr->cfg.txConfirmation(VWTP_OK);
        }
        chPtr->txState = VWTP_IDLE;
    }
}

static void VwTp_HandleTx(VwTp_ChannelType * const chPtr)
{
    uint16_t tmp;
    uint8_t dlc;
    uint8_t msg[8];
    if (chPtr->txDelayTicks > 0u)
    {
        return;
    }
    if ( VWTP_WAIT == chPtr->txState )
    {
        if ((chPtr->txSize < 8u) || (((chPtr->txSize)-(chPtr->txOffset)) < 8u))
        {
            dlc = ((chPtr->txSize)-(chPtr->txOffset))+1u;
            if (dlc != 1)
            {
                msg[0] = 0x10u | chPtr->seqCntTx; // single frame or last frame
                for (tmp=0;tmp<(dlc-1);tmp++)
                {
                    msg[tmp+1] = chPtr->txBuffer[tmp+(chPtr->txOffset)];
                }
                if (CAN_OK == VWTP_SENDMESSAGE(chPtr->cfg.txId,dlc,msg))
                {
                    VwTp_ArmTxDelay(chPtr);
                    chPtr->txState = VWTP_ACK;
                }
            }
            else
            {
                msg[0] = 0xA3; // alive check
                if (CAN_OK == VWTP_SENDMESSAGE(chPtr->cfg.txId,dlc,msg))
                {
                    VwTp_ArmTxDelay(chPtr);
                    chPtr->txState = VWTP_FINISHED;
                }
            }
        }
        else
        {
            uint8_t blockSize = chPtr->peerBlockSize;
            uint8_t requestAck = 0u;
            if ((blockSize < 1u) || (blockSize > 15u))
            {
                blockSize = ((chPtr->cfg.blockSize >= 1u) && (chPtr->cfg.blockSize <= 15u))
                                ? chPtr->cfg.blockSize
                                : 0x0Fu;
            }
            requestAck = ((uint8_t)(chPtr->txBlockCnt + 1u) >= blockSize) ? 1u : 0u;

            dlc = 8;
            msg[0] = (0u != requestAck) ? (0x00u | chPtr->seqCntTx) : (0x20u | chPtr->seqCntTx);
            for (tmp=0;tmp<7u;tmp++)
            {
                msg[tmp+1u] = chPtr->txBuffer[tmp+(chPtr->txOffset)];
            }
            if (CAN_OK == VWTP_SENDMESSAGE(chPtr->cfg.txId,dlc,msg))
            {
                VwTp_ArmTxDelay(chPtr);
                if (0u != requestAck)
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
        }
    }
    else if ((VWTP_IDLE == chPtr->txState) && (0 != chPtr->txFlags.ack))
    {
        #if (0 != CONFIG_VWTP_NAV_ROUTING)
        if (VWTP_TXTASK_ACK_READY == chPtr->txFlags.ack)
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
    }
    else if ((VWTP_IDLE == chPtr->txState) && (0 != chPtr->txFlags.brk))
    {
        VwTp_sendBreak(chPtr);
    }
    else if (((VWTP_IDLE == chPtr->txState) || (VWTP_CONNECT == chPtr->txState)) && (0 != chPtr->txFlags.params))
    {
        VwTp_sendTpParams(chPtr, (chPtr->txFlags.params & VWTP_TPPARAMS_MASK));
    }
    else
    {
        // No task to do
    }
}

