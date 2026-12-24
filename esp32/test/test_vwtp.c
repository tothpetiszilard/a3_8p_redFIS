#include "unity.h"
#include <stdlib.h>
#define INC_FREERTOS_H
#define INC_TASK_H
#define portTICK_PERIOD_MS (1000u / 200u)

typedef uint32_t TaskHandle_t;
typedef void (* TaskFunction_t)( void * );

uint32_t xTaskCreatePinnedToCore( TaskFunction_t pvTaskCode,
                                        const char * const pcName,
                                        const uint32_t usStackDepth,
                                        void * const pvParameters,
                                        uint32_t uxPriority,
                                        TaskHandle_t * const pvCreatedTask,
                                        const uint32_t xCoreID)
                                        {
                                            *pvCreatedTask = 0x55AA;
                                            return 0;
                                        }
void vTaskSuspendAll(void)
{

}
void xTaskResumeAll(void)
{

}
void vTaskDelay(uint32_t delay)
{

}

#include "vwtp.c"
#include "vwtp_cfg.c"

#include "mock_canWrapper.h"
#include "mock_dashapp.h"
#include "mock_navapp.h"
#include "mock_kwp.h"
#include <stdbool.h>

void setup(void)
{

}

void tearDown(void)
{

}

void test_VwTp_Init(void)
{
    for (uint32_t i = 0;i < (sizeof(vwtp_channels)/sizeof(vwtp_channels[0]));i++ )
    {
        vwtp_channels[i].txState = VWTP_FINISHED; // Set it to wrong
        vwtp_channels[i].rxState = VWTP_FINISHED; // Set it to wrong
        vwtp_channels[i].seqCntRx = 0; // Init should set if to 0xF
    }
    VwTp_Init(); // Call SUT

    for (uint32_t i = 0;i < (sizeof(vwtp_channels)/sizeof(vwtp_channels[0]));i++ )
    {
        TEST_ASSERT_EQUAL(VWTP_CONNECT, vwtp_channels[i].txState);
        TEST_ASSERT_EQUAL(VWTP_CONNECT, vwtp_channels[i].rxState);
        TEST_ASSERT_EQUAL(0xF, vwtp_channels[i].seqCntRx);
        TEST_ASSERT_EQUAL(0, vwtp_channels[i].seqCntTx); // Shall remain 0
        TEST_ASSERT_EQUAL(0, vwtp_channels[i].ackSeqCntTx); // Shall remain 0
        TEST_ASSERT_EQUAL(0, vwtp_channels[i].ackSeqCntRx); // Shall remain 0
    }
}

void test_VwTp_Connect(void)
{
    VwTp_ReturnType result = VWTP_ERR;
    bool diag_configured = false;
    VwTp_ChannelType * chPtr= NULL;
    for (uint32_t i = 0;i < (sizeof(vwtp_channels)/sizeof(vwtp_channels[0]));i++ )
    {
        if (VWTP_DIAG == vwtp_channels[i].cfg.mode)
        {
            diag_configured = true;
            vwtp_channels[i].cfg.txId = 0x200u;
            vwtp_channels[i].txState = VWTP_CONNECT;
            chPtr = &vwtp_channels[i];
            break;
        }
    }
    if (true == diag_configured)
    {

        Can_Write_ExpectAndReturn((uint16_t)0x200u,(uint8_t)7u,(uint8_t *)NULL,(uint8_t)CAN_OK);
        Can_Write_IgnoreArg_dataPtr();
        result = VwTp_Connect(0x01u);
        TEST_ASSERT_EQUAL(0x201u, chPtr->cfg.rxId);
        TEST_ASSERT_EQUAL(VWTP_OK, result);
    }
    else
    {
        result = VwTp_Connect(0x01u);
        TEST_ASSERT_EQUAL(VWTP_ERR, result);
    }
}

void test_VwTp_HandleTxTimeout_Normal(void)
{
    VwTp_ChannelType * chPtr= NULL;
    for (uint32_t i = 0;i < (sizeof(vwtp_channels)/sizeof(vwtp_channels[0]));i++ )
    {
        chPtr = &vwtp_channels[i];
        chPtr->txState = VWTP_IDLE;
        chPtr->txTimeout = 1;
        VwTp_HandleTxTimeout(chPtr);
        TEST_ASSERT_EQUAL(0, chPtr->txTimeout);
    }
}

void test_VwTp_HandleTxTimeout_Increment(void)
{
    VwTp_ChannelType * chPtr= NULL;
    for (uint32_t i = 0;i < (sizeof(vwtp_channels)/sizeof(vwtp_channels[0]));i++ )
    {
        chPtr = &vwtp_channels[i];
        chPtr->txState = VWTP_ACK;
        chPtr->txTimeout = 0;
        VwTp_HandleTxTimeout(chPtr);
        TEST_ASSERT_EQUAL(1u , chPtr->txTimeout);
    }
}

void test_VwTp_HandleTxTimeout_ResendAck(void)
{
    VwTp_ChannelType * chPtr= NULL;
    uint16_t maxTime = 0;
    for (uint32_t i = 0;i < (sizeof(vwtp_channels)/sizeof(vwtp_channels[0]));i++ )
    {
        chPtr = &vwtp_channels[i];
        chPtr->peerAckTimeout = chPtr->cfg.ackTimeout;
        maxTime = VwTp_DecodeTimeoutTicks(chPtr->cfg.ackTimeout);
        chPtr->txState = VWTP_ACK;
        chPtr->txTimeout = maxTime;
        //chPtr->ackSeqCntTx = 0x9;
        //chPtr->seqCntTx = 0xA;
        chPtr->txSize = 0;
        VwTp_HandleTxTimeout(chPtr);
        TEST_ASSERT_EQUAL(0 , chPtr->txOffset);
        TEST_ASSERT_EQUAL(0, chPtr->txTimeout);
        //TEST_ASSERT_EQUAL(chPtr->ackSeqCntTx, chPtr->seqCntTx);
        TEST_ASSERT_EQUAL(VWTP_IDLE, chPtr->txState);
    }
}

void test_VwTp_HandleTxTimeout_ResendData1(void)
{
    VwTp_ChannelType * chPtr= NULL;
    uint16_t maxTime = 0;
    for (uint32_t i = 0;i < (sizeof(vwtp_channels)/sizeof(vwtp_channels[0]));i++ )
    {
        chPtr = &vwtp_channels[i];
        chPtr->peerAckTimeout = chPtr->cfg.ackTimeout;
        maxTime = VwTp_DecodeTimeoutTicks(chPtr->cfg.ackTimeout);
        chPtr->txState = VWTP_ACK;
        chPtr->txTimeout = maxTime;
        chPtr->ackSeqCntTx = 0x9;
        chPtr->seqCntTx = 0xA;
        chPtr->txSize = 10;
        VwTp_HandleTxTimeout(chPtr);
        TEST_ASSERT_EQUAL(0 , chPtr->txOffset);
        TEST_ASSERT_EQUAL(0, chPtr->txTimeout);
        TEST_ASSERT_EQUAL(chPtr->ackSeqCntTx, chPtr->seqCntTx);
        TEST_ASSERT_EQUAL(VWTP_WAIT, chPtr->txState);
    }
}

void test_VwTp_HandleTxTimeout_ResendData2(void)
{
    VwTp_ChannelType * chPtr= NULL;
    uint16_t maxTime = 0;
    for (uint32_t i = 0;i < (sizeof(vwtp_channels)/sizeof(vwtp_channels[0]));i++ )
    {
        chPtr = &vwtp_channels[i];
        chPtr->peerAckTimeout = chPtr->cfg.ackTimeout;
        maxTime = VwTp_DecodeTimeoutTicks(chPtr->cfg.ackTimeout);
        chPtr->txState = VWTP_ACK;
        chPtr->txTimeout = maxTime + 10;
        chPtr->ackSeqCntTx = 0x9;
        chPtr->seqCntTx = 0xA;
        chPtr->txSize = 10;
        VwTp_HandleTxTimeout(chPtr);
        TEST_ASSERT_EQUAL(0 , chPtr->txOffset);
        TEST_ASSERT_EQUAL(0, chPtr->txTimeout);
        TEST_ASSERT_EQUAL(chPtr->ackSeqCntTx, chPtr->seqCntTx);
        TEST_ASSERT_EQUAL(VWTP_WAIT, chPtr->txState);
    }
}

void test_VwTp_Send_OK(void)
{
    VwTp_ChannelType * chPtr= NULL;
    VwTp_ReturnType retVal = VWTP_ERR;
    uint8_t msgToSend[VWTP_TXBUFFERSIZE];
    for (uint32_t i = 0;i < (sizeof(vwtp_channels)/sizeof(vwtp_channels[0]));i++ )
    {
        for(uint32_t cnt=0;cnt < sizeof(chPtr->txBuffer);cnt++)
        {
            chPtr = &vwtp_channels[i];
            for(uint32_t s=0;s < cnt;s++)
            {
                msgToSend[s] = (uint8_t)rand();
            }
            chPtr->txSize = 0;
            chPtr->txOffset = 255;
            chPtr->txState = VWTP_IDLE;
            retVal = VwTp_Send(i,msgToSend,cnt);
            TEST_ASSERT_EQUAL(VWTP_OK, retVal);
            TEST_ASSERT_EQUAL(cnt, chPtr->txSize);
            TEST_ASSERT_EQUAL(0, chPtr->txOffset);
            TEST_ASSERT_EQUAL(VWTP_WAIT, chPtr->txState);
            for(uint32_t v=0;v < cnt;v++)
            {
                TEST_ASSERT_EQUAL(msgToSend[v], chPtr->txBuffer[v]);
            }
        }
    }
}

void test_VwTp_Send_StateConnect(void)
{
    VwTp_ChannelType * chPtr = NULL;
    VwTp_ReturnType retVal = VWTP_ERR;
    uint8_t msgToSend[VWTP_TXBUFFERSIZE];
    for (uint32_t i = 0;i < (sizeof(vwtp_channels)/sizeof(vwtp_channels[0]));i++ )
    {
        chPtr = &vwtp_channels[i];
        chPtr->txSize = 0;
        chPtr->txOffset = 0;
        chPtr->txFlags.params = 0;
        chPtr->txState = VWTP_CONNECT;
        chPtr->rxState = VWTP_CONNECT;
        retVal = VwTp_Send(i,msgToSend,0xAA);
        if (VWTP_DIAG != chPtr->cfg.mode)
        {
            TEST_ASSERT_EQUAL(VWTP_PENDING, retVal);
            TEST_ASSERT_EQUAL(VWTP_TPPARAMS_REQUEST, chPtr->txFlags.params);
            TEST_ASSERT_EQUAL(0, chPtr->txSize);
            TEST_ASSERT_EQUAL(0, chPtr->txOffset);
            TEST_ASSERT_EQUAL(VWTP_CONNECT, chPtr->txState);
            TEST_ASSERT_EQUAL(VWTP_IDLE, chPtr->rxState);
        }
        else
        {
            TEST_ASSERT_EQUAL(0, chPtr->txFlags.params);
            TEST_ASSERT_EQUAL(0, chPtr->txSize);
            TEST_ASSERT_EQUAL(0, chPtr->txOffset);
            TEST_ASSERT_EQUAL(VWTP_CONNECT, chPtr->txState);
            TEST_ASSERT_EQUAL(VWTP_CONNECT, chPtr->rxState);
        }
    }
}

void test_VwTp_Send_SizeError(void)
{
    VwTp_ChannelType * chPtr= NULL;
    VwTp_ReturnType retVal = VWTP_ERR;
    uint8_t msgToSend[VWTP_TXBUFFERSIZE];
    for (uint32_t i = 0;i < (sizeof(vwtp_channels)/sizeof(vwtp_channels[0]));i++ )
    {
        for(uint32_t cnt = (1 + sizeof(chPtr->txBuffer));cnt < UINT16_MAX;cnt++)
        {
            chPtr = &vwtp_channels[i];
            chPtr->txSize = 0;
            chPtr->txOffset = 0x55;
            chPtr->txState = VWTP_IDLE;
            retVal = VwTp_Send(i,msgToSend,cnt);
            TEST_ASSERT_EQUAL(VWTP_ERR, retVal);
            TEST_ASSERT_EQUAL(0, chPtr->txSize);
            TEST_ASSERT_EQUAL(0x55, chPtr->txOffset);
            TEST_ASSERT_EQUAL(VWTP_IDLE, chPtr->txState);
        }
    }
}

void test_VwTp_Send_StateError(void)
{
    VwTp_ChannelType * chPtr= NULL;
    VwTp_ReturnType retVal = VWTP_ERR;
    uint8_t msgToSend[VWTP_TXBUFFERSIZE];
    for (uint32_t i = 0;i < (sizeof(vwtp_channels)/sizeof(vwtp_channels[0]));i++ )
    {
        for(uint32_t cnt = (1 + sizeof(chPtr->txBuffer));cnt < UINT16_MAX;cnt++)
        {
            chPtr = &vwtp_channels[i];
            chPtr->txSize = 25;
            chPtr->txOffset = 0x55;
            chPtr->txState = VWTP_WAIT;
            retVal = VwTp_Send(i,msgToSend,cnt);
            TEST_ASSERT_EQUAL(VWTP_ERR, retVal);
            TEST_ASSERT_EQUAL(25, chPtr->txSize);
            TEST_ASSERT_EQUAL(0x55, chPtr->txOffset);
            TEST_ASSERT_EQUAL(VWTP_WAIT, chPtr->txState);
        }
    }
}

void test_VwTp_Receive_DiagConnect(void)
{
    bool diag_configured = false;
    uint8_t msgRx[7] = 
    {
        0x00u,
        0xD0u,
        0x00u,
        0x03u,
        0x40u,
        0x07u,
        0x01u
    };
    VwTp_ChannelType * chPtr= NULL;
    for (uint32_t i = 0;i < (sizeof(vwtp_channels)/sizeof(vwtp_channels[0]));i++ )
    {
        if (VWTP_DIAG == vwtp_channels[i].cfg.mode)
        {
            diag_configured = true;
            vwtp_channels[i].cfg.txId = 0x200u;
            vwtp_channels[i].txState = VWTP_CONNECT;
            chPtr = &vwtp_channels[i];
            break;
        }
    }
    if(true == diag_configured)
    {
        chPtr->rxState = VWTP_CONNECT;
        VwTp_Receive(chPtr->cfg.rxId,sizeof(msgRx),msgRx);
        TEST_ASSERT_EQUAL(0x300u, chPtr->cfg.rxId);
        TEST_ASSERT_EQUAL(0x740u, chPtr->cfg.txId);
        TEST_ASSERT_EQUAL(VWTP_IDLE, chPtr->rxState);
        TEST_ASSERT_EQUAL(VWTP_IDLE, chPtr->txState);
        TEST_ASSERT_EQUAL(VWTP_TPPARAMS_REQUEST, chPtr->txFlags.params);
    }
}

void test_VwTp_Receive_A1(void)
{
    VwTp_ChannelType * chPtr= NULL;
    uint8_t msgRx[6] = 
    {
        0xA1, 0x0F, 0x8A, 0xFF, 0x4A, 0xFF
    };
    for (uint32_t i = 0;i < (sizeof(vwtp_channels)/sizeof(vwtp_channels[0]));i++ )
    {
        chPtr = &vwtp_channels[i];
        chPtr->txState = VWTP_IDLE;
        VwTp_Receive(chPtr->cfg.rxId,sizeof(msgRx),msgRx);
        TEST_ASSERT_EQUAL(VWTP_FINISHED, chPtr->txState);
        TEST_ASSERT_EQUAL(0x0Fu, chPtr->peerBlockSize);
        TEST_ASSERT_EQUAL(0x8Au, chPtr->peerAckTimeout);
        TEST_ASSERT_EQUAL(VwTp_DecodeTimeoutTicks(0x4Au), chPtr->peerIpsTicks);
    }
}

void test_VwTp_Receive_A3(void)
{
    VwTp_ChannelType * chPtr= NULL;
    uint8_t msgRx[1] = 
    {
        0xA3
    };
    for (uint32_t i = 0;i < (sizeof(vwtp_channels)/sizeof(vwtp_channels[0]));i++ )
    {
        chPtr = &vwtp_channels[i];
        chPtr->txState = VWTP_IDLE;
        VwTp_Receive(chPtr->cfg.rxId,sizeof(msgRx),msgRx);
        TEST_ASSERT_EQUAL(VWTP_TPPARAMS_RESPONSE, chPtr->txFlags.params);
        TEST_ASSERT_EQUAL(VWTP_IDLE, chPtr->txState);
    }
}

void test_VwTp_Receive_A0(void)
{
    VwTp_ChannelType * chPtr= NULL;
    uint8_t msgRx[6] = 
    {
        0xA0, 0x0F, 0x8A, 0xFF, 0x32, 0xFF
    };
    for (uint32_t i = 0;i < (sizeof(vwtp_channels)/sizeof(vwtp_channels[0]));i++ )
    {
        chPtr = &vwtp_channels[i];
        chPtr->txState = VWTP_CONNECT;
        VwTp_Receive(chPtr->cfg.rxId,sizeof(msgRx),msgRx);
        TEST_ASSERT_EQUAL(VWTP_TPPARAMS_RESPONSE, chPtr->txFlags.params);
        TEST_ASSERT_EQUAL(VWTP_IDLE, chPtr->txState);
    }
}

void test_VwTp_Receive_SF(void)
{
    VwTp_ChannelType * chPtr= NULL;
    uint8_t msgRx[5] =
    {
        0x10, 0x00, 0x02, 0x10, 0x89
    };
    /* The nav routing channel asks the app (NavApp) whether it may deliver */
    NavApp_GetRxStatus_IgnoreAndReturn(NAVAPP_OK);
    for (uint32_t i = 0;i < (sizeof(vwtp_channels)/sizeof(vwtp_channels[0]));i++ )
    {
        chPtr = &vwtp_channels[i];
        chPtr->rxState = VWTP_IDLE;
        chPtr->seqCntRx = 0xFu;
        VwTp_Receive(chPtr->cfg.rxId,sizeof(msgRx),msgRx);
        TEST_ASSERT_EQUAL(0, chPtr->seqCntRx);
        TEST_ASSERT_EQUAL(sizeof(msgRx)-1u, chPtr->rxSize);
        TEST_ASSERT_EQUAL(1u, chPtr->txFlags.ack);
        TEST_ASSERT_EQUAL(VWTP_ACK, chPtr->rxState);
        for (uint8_t dlc=0; dlc < chPtr->rxSize; dlc++)
        {
            TEST_ASSERT_EQUAL(msgRx[dlc+1], chPtr->rxBuffer[dlc]);
        }
    }
}

void test_VwTp_Receive_FF(void)
{
    VwTp_ChannelType * chPtr= NULL;
    uint8_t msgRx[8] = 
    {
        0x22, 0x00, 0x30, 0x5A, 0x9B, 0x30, 0x33, 0x47
    };
    for (uint32_t i = 0;i < (sizeof(vwtp_channels)/sizeof(vwtp_channels[0]));i++ )
    {
        chPtr = &vwtp_channels[i];
        chPtr->rxState = VWTP_IDLE;
        chPtr->seqCntRx = 0x1u;
        chPtr->rxSize = 0;
        VwTp_Receive(chPtr->cfg.rxId,sizeof(msgRx),msgRx);
        TEST_ASSERT_EQUAL(2u, chPtr->seqCntRx);
        TEST_ASSERT_EQUAL(sizeof(msgRx)-1u, chPtr->rxSize);
        TEST_ASSERT_EQUAL(VWTP_WAIT, chPtr->rxState);
        for (uint8_t dlc=0; dlc < chPtr->rxSize; dlc++)
        {
            TEST_ASSERT_EQUAL(msgRx[dlc+1], chPtr->rxBuffer[dlc]);
        }
    }
}

void test_VwTp_Receive_CF(void)
{
    VwTp_ChannelType * chPtr= NULL;
    uint8_t msgRx[8] = 
    {
        0x23, 0x39, 0x30, 0x36, 0x30, 0x32, 0x31, 0x4A
    };
    for (uint32_t i = 0;i < (sizeof(vwtp_channels)/sizeof(vwtp_channels[0]));i++ )
    {
        chPtr = &vwtp_channels[i];
        chPtr->rxState = VWTP_WAIT;
        chPtr->seqCntRx = 0x2u;
        chPtr->rxSize = 7u;
        VwTp_Receive(chPtr->cfg.rxId,sizeof(msgRx),msgRx);
        TEST_ASSERT_EQUAL(3u, chPtr->seqCntRx);
        TEST_ASSERT_EQUAL(7u + (sizeof(msgRx)-1u), chPtr->rxSize);
        TEST_ASSERT_EQUAL(VWTP_WAIT, chPtr->rxState);
        for (uint8_t dlc=0; dlc < (sizeof(msgRx)-1); dlc++)
        {
            TEST_ASSERT_EQUAL(msgRx[dlc+1], chPtr->rxBuffer[7u + dlc]);
        }
    }
}

void test_VwTp_Receive_ACK(void)
{
    VwTp_ChannelType * chPtr= NULL;
    uint8_t msgRx[1] = 
    {
        0xB4u
    };
    for (uint32_t i = 0;i < (sizeof(vwtp_channels)/sizeof(vwtp_channels[0]));i++ )
    {
        chPtr = &vwtp_channels[i];
        chPtr->txState = VWTP_ACK;
        chPtr->seqCntTx = 0x3u;
        chPtr->txSize = 7;
        VwTp_Receive(chPtr->cfg.rxId,sizeof(msgRx),msgRx);
        TEST_ASSERT_EQUAL(4u, chPtr->seqCntTx);
        TEST_ASSERT_EQUAL(4u, chPtr->ackSeqCntTx);
        TEST_ASSERT_EQUAL(0u, chPtr->txSize);
        TEST_ASSERT_EQUAL(0u, chPtr->txOffset);
        TEST_ASSERT_EQUAL(VWTP_FINISHED, chPtr->txState);
    }
}

void test_VwTp_Receive_ACK_SeqMismatch(void)
{
    VwTp_ChannelType * chPtr= NULL;
    uint8_t msgRx[1] = 
    {
        0xB2u
    };
    for (uint32_t i = 0;i < (sizeof(vwtp_channels)/sizeof(vwtp_channels[0]));i++ )
    {
        chPtr = &vwtp_channels[i];
        chPtr->txState = VWTP_ACK;
        chPtr->seqCntTx = 0x3u;
        chPtr->txSize = 10;
        chPtr->txOffset = 7;
        chPtr->peerIpsTicks = 2u;
        chPtr->txDelayTicks = 0u;
        chPtr->txBlockCnt = 1u;
        chPtr->txRetryCnt = 0u;
        VwTp_Receive(chPtr->cfg.rxId,sizeof(msgRx),msgRx);
        TEST_ASSERT_EQUAL(2u, chPtr->seqCntTx);
        TEST_ASSERT_EQUAL(2u, chPtr->ackSeqCntTx);
        TEST_ASSERT_EQUAL(10u, chPtr->txSize);
        TEST_ASSERT_EQUAL(0u, chPtr->txOffset);
        TEST_ASSERT_EQUAL(3u, chPtr->txDelayTicks);
        TEST_ASSERT_EQUAL(VWTP_WAIT, chPtr->txState);
    }
}

void test_VwTp_Receive_ACK_SeqMismatch_PartialRewind(void)
{
    VwTp_ChannelType * chPtr= NULL;
    uint8_t msgRx[1] =
    {
        0xB2u
    };
    for (uint32_t i = 0;i < (sizeof(vwtp_channels)/sizeof(vwtp_channels[0]));i++ )
    {
        chPtr = &vwtp_channels[i];
        chPtr->txState = VWTP_ACK;
        chPtr->seqCntTx = 0x3u;
        chPtr->txSize = 20;
        chPtr->txOffset = 14;
        chPtr->peerIpsTicks = 2u;
        chPtr->txDelayTicks = 0u;
        chPtr->txBlockCnt = 2u;
        chPtr->txRetryCnt = 0u;
        VwTp_Receive(chPtr->cfg.rxId,sizeof(msgRx),msgRx);
        TEST_ASSERT_EQUAL(2u, chPtr->seqCntTx);
        TEST_ASSERT_EQUAL(2u, chPtr->ackSeqCntTx);
        TEST_ASSERT_EQUAL(20u, chPtr->txSize);
        TEST_ASSERT_EQUAL(7u, chPtr->txOffset);
        TEST_ASSERT_EQUAL(3u, chPtr->txDelayTicks);
        TEST_ASSERT_EQUAL(VWTP_WAIT, chPtr->txState);
    }
}

void test_VwTp_Receive_ACK_SeqMismatch_CurrentFrameAndWrap(void)
{
    VwTp_ChannelType * chPtr= NULL;
    uint8_t msgRxSame[1] = { 0xB2u };
    uint8_t msgRxWrap[1] = { 0xBFu };
    for (uint32_t i = 0;i < (sizeof(vwtp_channels)/sizeof(vwtp_channels[0]));i++ )
    {
        chPtr = &vwtp_channels[i];
        // Replaying the last sent frame keeps txOffset at that frame
        chPtr->txState = VWTP_ACK;
        chPtr->seqCntTx = 0x2u;
        chPtr->txSize = 10;
        chPtr->txOffset = 7;
        chPtr->peerIpsTicks = 2u;
        chPtr->txDelayTicks = 0u;
        chPtr->txBlockCnt = 1u;
        chPtr->txRetryCnt = 0u;
        VwTp_Receive(chPtr->cfg.rxId,sizeof(msgRxSame),msgRxSame);
        TEST_ASSERT_EQUAL(2u, chPtr->seqCntTx);
        TEST_ASSERT_EQUAL(2u, chPtr->ackSeqCntTx);
        TEST_ASSERT_EQUAL(7u, chPtr->txOffset);
        TEST_ASSERT_EQUAL(VWTP_WAIT, chPtr->txState);

        // Sequence wrap-around from 0x0 back to 0xF rewinds 1 frame (7 bytes)
        chPtr->txState = VWTP_ACK;
        chPtr->seqCntTx = 0x0u;
        chPtr->txSize = 20;
        chPtr->txOffset = 14;
        chPtr->peerIpsTicks = 2u;
        chPtr->txDelayTicks = 0u;
        chPtr->txBlockCnt = 1u;
        chPtr->txRetryCnt = 0u;
        VwTp_Receive(chPtr->cfg.rxId,sizeof(msgRxWrap),msgRxWrap);
        TEST_ASSERT_EQUAL(0xFu, chPtr->seqCntTx);
        TEST_ASSERT_EQUAL(0xFu, chPtr->ackSeqCntTx);
        TEST_ASSERT_EQUAL(7u, chPtr->txOffset);
        TEST_ASSERT_EQUAL(VWTP_WAIT, chPtr->txState);
    }
}

void test_VwTp_Receive_ACK_SeqMismatch_StaleAckIgnored(void)
{
    /* The referenced sequence lies outside the current block: stale ACK, no rewind */
    VwTp_ChannelType * chPtr= NULL;
    uint8_t msgRx[1] =
    {
        0xB2u
    };
    for (uint32_t i = 0;i < (sizeof(vwtp_channels)/sizeof(vwtp_channels[0]));i++ )
    {
        chPtr = &vwtp_channels[i];
        chPtr->txState = VWTP_ACK;
        chPtr->seqCntTx = 0x3u;
        chPtr->ackSeqCntTx = 0u;
        chPtr->txSize = 10;
        chPtr->txOffset = 7;
        chPtr->peerIpsTicks = 2u;
        chPtr->txDelayTicks = 0u;
        chPtr->txBlockCnt = 0u;
        chPtr->txRetryCnt = 0u;
        VwTp_Receive(chPtr->cfg.rxId,sizeof(msgRx),msgRx);
        TEST_ASSERT_EQUAL(0x3u, chPtr->seqCntTx);
        TEST_ASSERT_EQUAL(0u, chPtr->ackSeqCntTx);
        TEST_ASSERT_EQUAL(10u, chPtr->txSize);
        TEST_ASSERT_EQUAL(7u, chPtr->txOffset);
        TEST_ASSERT_EQUAL(VWTP_ACK, chPtr->txState);
    }
}

void test_VwTp_Receive_ACK_SeqMismatch_RetriesExhaustedCloses(void)
{
    /* Retry budget exhausted: the channel is torn down instead of rewound */
    VwTp_ChannelType * chPtr= NULL;
    uint8_t msgRx[1] =
    {
        0xB2u
    };
    DashApp_TxConfirmation_Ignore();
    Kwp_TxConfirmation_Ignore();
    NavApp_TxConfirmation_Ignore();
    for (uint32_t i = 0;i < (sizeof(vwtp_channels)/sizeof(vwtp_channels[0]));i++ )
    {
        chPtr = &vwtp_channels[i];
        chPtr->txState = VWTP_ACK;
        chPtr->seqCntTx = 0x3u;
        chPtr->txSize = 10;
        chPtr->txOffset = 7;
        chPtr->peerIpsTicks = 2u;
        chPtr->txDelayTicks = 0u;
        chPtr->txBlockCnt = 1u;
        chPtr->txRetryCnt = VWTP_MAX_TX_RETRIES;
        Can_Write_ExpectAndReturn((uint16_t)chPtr->cfg.txId, 1u, NULL, CAN_OK);
        Can_Write_IgnoreArg_dataPtr();
        VwTp_Receive(chPtr->cfg.rxId,sizeof(msgRx),msgRx);
        TEST_ASSERT_EQUAL(0u, chPtr->seqCntTx);
        TEST_ASSERT_EQUAL(0u, chPtr->ackSeqCntTx);
        TEST_ASSERT_EQUAL(0u, chPtr->txBlockCnt);
        TEST_ASSERT_EQUAL(0u, chPtr->txRetryCnt);
        TEST_ASSERT_EQUAL(VWTP_CONNECT, chPtr->txState);
    }
}

void test_VwTp_Receive_ACK_NotReady(void)
{
    VwTp_ChannelType * chPtr= NULL;
    uint8_t msgRx[1] = 
    {
        0x93u
    };
    const uint16_t expectedDelay = (uint16_t)((100u + VWTP_TICK_PERIOD_MS - 1u) / VWTP_TICK_PERIOD_MS);
    for (uint32_t i = 0;i < (sizeof(vwtp_channels)/sizeof(vwtp_channels[0]));i++ )
    {
        chPtr = &vwtp_channels[i];
        chPtr->txState = VWTP_ACK;
        chPtr->rxState = VWTP_IDLE;
        chPtr->seqCntTx = 0x3u;
        chPtr->txSize = 10;
        chPtr->txOffset = 7;
        chPtr->txTimeout = 5u;
        chPtr->txDelayTicks = 0u;
        VwTp_Receive(chPtr->cfg.rxId,sizeof(msgRx),msgRx);
        TEST_ASSERT_EQUAL(0u, chPtr->txTimeout);
        TEST_ASSERT_EQUAL(expectedDelay, chPtr->txDelayTicks);
        TEST_ASSERT_EQUAL(3u, chPtr->seqCntTx);
        TEST_ASSERT_EQUAL(3u, chPtr->ackSeqCntTx);
        TEST_ASSERT_EQUAL(10u, chPtr->txSize);
        TEST_ASSERT_EQUAL(7u, chPtr->txOffset);
        TEST_ASSERT_EQUAL(VWTP_WAIT, chPtr->txState);
        // HandleTx must stay gated while txDelayTicks > 0
        VwTp_HandleTx(chPtr);
        TEST_ASSERT_EQUAL(VWTP_WAIT, chPtr->txState);
    }
}

void test_VwTp_Receive_Close(void)
{
    VwTp_ChannelType * chPtr= NULL;
    uint8_t msgRx[1] = 
    {
        0xA8u
    };
    for (uint32_t i = 0;i < (sizeof(vwtp_channels)/sizeof(vwtp_channels[0]));i++ )
    {
        chPtr = &vwtp_channels[i];
        chPtr->txState = VWTP_WAIT;
        Can_Write_ExpectAndReturn(chPtr->cfg.txId,(uint8_t)1u,(uint8_t *)NULL,(uint8_t)CAN_OK);
        Can_Write_IgnoreArg_dataPtr();
        if (NULL != chPtr->cfg.txConfirmation)
        {
            if (DashApp_TxConfirmation == chPtr->cfg.txConfirmation)
            {
                DashApp_TxConfirmation_Expect(VWTP_ERR);
            }
            else if (Kwp_TxConfirmation == chPtr->cfg.txConfirmation)
            {
                Kwp_TxConfirmation_Expect(VWTP_ERR);
            }
            else if (NavApp_TxConfirmation == chPtr->cfg.txConfirmation)
            {
                NavApp_TxConfirmation_Expect(VWTP_ERR);
            }
            else 
            {
                /* Unknown */
            }
            
        }
        VwTp_Receive(chPtr->cfg.rxId,sizeof(msgRx),msgRx);
        TEST_ASSERT_EQUAL(0u, chPtr->seqCntTx);
        TEST_ASSERT_EQUAL(0xFu, chPtr->seqCntRx);
        TEST_ASSERT_EQUAL(0u, chPtr->txSize);
        TEST_ASSERT_EQUAL(0u, chPtr->rxSize);
        TEST_ASSERT_EQUAL(VWTP_CONNECT, chPtr->txState);
        if (VWTP_DIAG == chPtr->cfg.mode)
        {
            TEST_ASSERT_EQUAL(VWTP_CONNECT, chPtr->rxState);
            TEST_ASSERT_EQUAL(0x200, chPtr->cfg.txId);
            TEST_ASSERT_EQUAL(0, chPtr->cfg.rxId);
        }
        else
        {
            TEST_ASSERT_EQUAL(VWTP_IDLE, chPtr->rxState);
        }
    }
}

void test_VwTp_Receive_Break_NotZero(void)
{
    VwTp_ChannelType * chPtr= NULL;
    uint8_t msgRx[1] = 
    {
        0xA4u
    };
    for (uint32_t i = 0;i < (sizeof(vwtp_channels)/sizeof(vwtp_channels[0]));i++ )
    {
        chPtr = &vwtp_channels[i];
        chPtr->rxState = VWTP_IDLE;
        chPtr->txState = VWTP_ACK;
        chPtr->txOffset = 0x3u;
        chPtr->ackSeqCntTx = 3;
        chPtr->seqCntTx = 4;
        chPtr->txSize = 7;
        VwTp_Receive(chPtr->cfg.rxId,sizeof(msgRx),msgRx);
        TEST_ASSERT_EQUAL(0u, chPtr->txOffset);
        TEST_ASSERT_EQUAL(chPtr->ackSeqCntTx, chPtr->seqCntTx);
        TEST_ASSERT_EQUAL(VWTP_WAIT, chPtr->txState);
    }
}

void test_VwTp_Receive_Break_Zero(void)
{
    VwTp_ChannelType * chPtr= NULL;
    uint8_t msgRx[1] = 
    {
        0xA4u
    };
    for (uint32_t i = 0;i < (sizeof(vwtp_channels)/sizeof(vwtp_channels[0]));i++ )
    {
        chPtr = &vwtp_channels[i];
        chPtr->rxState = VWTP_IDLE;
        chPtr->txState = VWTP_WAIT;
        chPtr->txOffset = 0x3u;
        chPtr->txSize = 0;
        VwTp_Receive(chPtr->cfg.rxId,sizeof(msgRx),msgRx);
        TEST_ASSERT_EQUAL(0u, chPtr->txOffset);
        TEST_ASSERT_EQUAL(VWTP_IDLE, chPtr->txState);
    }
}

void test_VwTp_HandleTx_RespectsPeerBlockSize(void)
{
    VwTp_ChannelType * chPtr = NULL;
    uint8_t payload[20];
    uint8_t pciFrame0 = 0x20u;
    uint8_t pciFrame1 = 0x01u;
    uint8_t pciFrame2 = 0x12u;
    uint8_t ackBlock1[1] = { 0xB2u };
    uint8_t ackFinal[1] = { 0xB3u };

    for (uint8_t idx = 0u; idx < sizeof(payload); idx++)
    {
        payload[idx] = idx;
    }

    for (uint32_t i = 0; i < (sizeof(vwtp_channels)/sizeof(vwtp_channels[0])); i++)
    {
        chPtr = &vwtp_channels[i];
        chPtr->txState = VWTP_IDLE;
        chPtr->rxState = VWTP_IDLE;
        chPtr->seqCntTx = 0u;
        chPtr->ackSeqCntTx = 0u;
        chPtr->txDelayTicks = 0u;
        chPtr->peerIpsTicks = 0u;
        chPtr->peerBlockSize = 2u;
        TEST_ASSERT_EQUAL(VWTP_OK, VwTp_Send((uint8_t)i, payload, sizeof(payload)));

        // Frame 0: intermediate (0x20), stays in VWTP_WAIT
        Can_Write_ExpectAndReturn(chPtr->cfg.txId, 8u, &pciFrame0, CAN_OK);
        VwTp_HandleTx(chPtr);
        TEST_ASSERT_EQUAL(VWTP_WAIT, chPtr->txState);
        TEST_ASSERT_EQUAL(7u, chPtr->txOffset);
        TEST_ASSERT_EQUAL(1u, chPtr->seqCntTx);
        TEST_ASSERT_EQUAL(1u, chPtr->txBlockCnt);

        // Frame 1: reaches peerBlockSize=2 with more data remaining -> 0x01, waits for ACK
        Can_Write_ExpectAndReturn(chPtr->cfg.txId, 8u, &pciFrame1, CAN_OK);
        VwTp_HandleTx(chPtr);
        TEST_ASSERT_EQUAL(VWTP_ACK, chPtr->txState);
        TEST_ASSERT_EQUAL(7u, chPtr->txOffset);
        TEST_ASSERT_EQUAL(1u, chPtr->seqCntTx);

        // ACK for block 1 advances offset and resumes TX for remaining 6 bytes
        VwTp_Receive(chPtr->cfg.rxId, sizeof(ackBlock1), ackBlock1);
        TEST_ASSERT_EQUAL(VWTP_WAIT, chPtr->txState);
        TEST_ASSERT_EQUAL(14u, chPtr->txOffset);
        TEST_ASSERT_EQUAL(14u, chPtr->txAckOffset);
        TEST_ASSERT_EQUAL(2u, chPtr->seqCntTx);
        TEST_ASSERT_EQUAL(2u, chPtr->ackSeqCntTx);
        TEST_ASSERT_EQUAL(0u, chPtr->txBlockCnt);

        // Frame 2: final 6 bytes -> 0x12 (dlc=7), waits for ACK
        Can_Write_ExpectAndReturn(chPtr->cfg.txId, 7u, &pciFrame2, CAN_OK);
        VwTp_HandleTx(chPtr);
        TEST_ASSERT_EQUAL(VWTP_ACK, chPtr->txState);

        // Final ACK completes transfer
        VwTp_Receive(chPtr->cfg.rxId, sizeof(ackFinal), ackFinal);
        TEST_ASSERT_EQUAL(VWTP_FINISHED, chPtr->txState);
        TEST_ASSERT_EQUAL(0u, chPtr->txSize);
        TEST_ASSERT_EQUAL(0u, chPtr->txOffset);
        TEST_ASSERT_EQUAL(0u, chPtr->txAckOffset);
        TEST_ASSERT_EQUAL(3u, chPtr->seqCntTx);
    }
}

void test_VwTp_HandleTx_BlockSizeOne_ExactMultipleOfSeven(void)
{
    VwTp_ChannelType * chPtr = NULL;
    uint8_t payload[14] = { 0 };
    uint8_t pciFrame0 = 0x00u;
    uint8_t pciFrame1 = 0x11u;
    uint8_t ack0[1] = { 0xB1u };
    uint8_t ack1[1] = { 0xB2u };

    for (uint32_t i = 0; i < (sizeof(vwtp_channels)/sizeof(vwtp_channels[0])); i++)
    {
        chPtr = &vwtp_channels[i];
        chPtr->txState = VWTP_IDLE;
        chPtr->rxState = VWTP_IDLE;
        chPtr->seqCntTx = 0u;
        chPtr->ackSeqCntTx = 0u;
        chPtr->txDelayTicks = 0u;
        chPtr->peerIpsTicks = 0u;
        chPtr->peerBlockSize = 1u;
        TEST_ASSERT_EQUAL(VWTP_OK, VwTp_Send((uint8_t)i, payload, sizeof(payload)));

        Can_Write_ExpectAndReturn(chPtr->cfg.txId, 8u, &pciFrame0, CAN_OK);
        VwTp_HandleTx(chPtr);
        TEST_ASSERT_EQUAL(VWTP_ACK, chPtr->txState);

        VwTp_Receive(chPtr->cfg.rxId, sizeof(ack0), ack0);
        TEST_ASSERT_EQUAL(VWTP_WAIT, chPtr->txState);
        TEST_ASSERT_EQUAL(7u, chPtr->txOffset);

        Can_Write_ExpectAndReturn(chPtr->cfg.txId, 8u, &pciFrame1, CAN_OK);
        VwTp_HandleTx(chPtr);
        TEST_ASSERT_EQUAL(VWTP_ACK, chPtr->txState);

        VwTp_Receive(chPtr->cfg.rxId, sizeof(ack1), ack1);
        TEST_ASSERT_EQUAL(VWTP_FINISHED, chPtr->txState);
        TEST_ASSERT_EQUAL(0u, chPtr->txSize);
    }
}

void test_VwTp_HandleTxTimeout_RewindsToLastAckedBlock(void)
{
    VwTp_ChannelType * chPtr = NULL;
    uint8_t payload[20] = { 0 };
    uint8_t pciFrame0 = 0x20u;
    uint8_t pciFrame1 = 0x01u;
    uint8_t pciFrame2 = 0x12u;
    uint8_t ackBlock1[1] = { 0xB2u };

    for (uint32_t i = 0; i < (sizeof(vwtp_channels)/sizeof(vwtp_channels[0])); i++)
    {
        uint16_t maxTime = 0u;
        chPtr = &vwtp_channels[i];
        chPtr->txState = VWTP_IDLE;
        chPtr->rxState = VWTP_IDLE;
        chPtr->seqCntTx = 0u;
        chPtr->ackSeqCntTx = 0u;
        chPtr->txDelayTicks = 0u;
        chPtr->peerIpsTicks = 0u;
        chPtr->peerBlockSize = 2u;
        chPtr->peerAckTimeout = chPtr->cfg.ackTimeout;
        maxTime = VwTp_DecodeTimeoutTicks(chPtr->cfg.ackTimeout);
        TEST_ASSERT_EQUAL(VWTP_OK, VwTp_Send((uint8_t)i, payload, sizeof(payload)));

        Can_Write_ExpectAndReturn(chPtr->cfg.txId, 8u, &pciFrame0, CAN_OK);
        VwTp_HandleTx(chPtr);
        Can_Write_ExpectAndReturn(chPtr->cfg.txId, 8u, &pciFrame1, CAN_OK);
        VwTp_HandleTx(chPtr);
        VwTp_Receive(chPtr->cfg.rxId, sizeof(ackBlock1), ackBlock1);

        // Send block 2 final frame and let ACK time out
        Can_Write_ExpectAndReturn(chPtr->cfg.txId, 7u, &pciFrame2, CAN_OK);
        VwTp_HandleTx(chPtr);
        chPtr->txTimeout = maxTime;
        VwTp_HandleTxTimeout(chPtr);

        TEST_ASSERT_EQUAL(VWTP_WAIT, chPtr->txState);
        TEST_ASSERT_EQUAL(14u, chPtr->txOffset);
        TEST_ASSERT_EQUAL(2u, chPtr->seqCntTx);
        TEST_ASSERT_EQUAL(0u, chPtr->txBlockCnt);

        // Clean up channel state for any subsequent tests
        chPtr->txSize = 0u;
        chPtr->txOffset = 0u;
        chPtr->txAckOffset = 0u;
        chPtr->txState = VWTP_IDLE;
    }
}

void test_VwTp_Connect_RollsBackRxIdOnCanWriteError(void)
{
    VwTp_ChannelType * chPtr = NULL;
    for (uint32_t i = 0u; i < (sizeof(vwtp_channels) / sizeof(vwtp_channels[0])); i++)
    {
        if (VWTP_DIAG == vwtp_channels[i].cfg.mode)
        {
            chPtr = &vwtp_channels[i];
            break;
        }
    }
    TEST_ASSERT_NOT_NULL(chPtr);
    chPtr->cfg.txId = 0x200u;
    chPtr->cfg.rxId = 0u;
    chPtr->txState = VWTP_CONNECT;

    Can_Write_ExpectAndReturn(0x200u, 7u, NULL, CAN_ERR);
    Can_Write_IgnoreArg_dataPtr();
    TEST_ASSERT_EQUAL(VWTP_ERR, VwTp_Connect(0x01u));
    TEST_ASSERT_EQUAL(0u, chPtr->cfg.rxId);
}

void test_VwTp_HandleTx_PrioritizesAckWhileWaitingForTxAck(void)
{
    VwTp_ChannelType * chPtr = &vwtp_channels[0];
    uint8_t expectedAck = 0xB3u;

    chPtr->txState = VWTP_ACK;
    chPtr->rxState = VWTP_ACK;
    chPtr->seqCntRx = 2u;
    chPtr->txDelayTicks = 0u;
    chPtr->peerIpsTicks = 0u;
    chPtr->txFlags.ack = VWTP_TXTASK_ACK_READY;

    Can_Write_ExpectAndReturn(chPtr->cfg.txId, 1u, &expectedAck, CAN_OK);
    VwTp_HandleTx(chPtr);
    TEST_ASSERT_EQUAL(0u, chPtr->txFlags.ack);
    TEST_ASSERT_EQUAL(VWTP_FINISHED, chPtr->rxState);
    TEST_ASSERT_EQUAL(VWTP_ACK, chPtr->txState);

    chPtr->rxState = VWTP_IDLE;
    chPtr->txState = VWTP_IDLE;
}

void test_VwTp_Receive_DuplicateFinalFrameReAcks(void)
{
    VwTp_ChannelType * chPtr = &vwtp_channels[0];
    uint8_t dupFrame[4] = { 0x15u, 0xAAu, 0xBBu, 0xCCu };

    chPtr->rxState = VWTP_ACK;
    chPtr->seqCntRx = 5u;
    chPtr->rxSize = 3u;
    chPtr->txFlags.ack = 0u;

    VwTp_Receive(chPtr->cfg.rxId, sizeof(dupFrame), dupFrame);
    TEST_ASSERT_EQUAL(VWTP_TXTASK_ACK_READY, chPtr->txFlags.ack);
    TEST_ASSERT_EQUAL(VWTP_ACK, chPtr->rxState);
    TEST_ASSERT_EQUAL(3u, chPtr->rxSize);

    chPtr->txFlags.ack = 0u;
    chPtr->rxState = VWTP_IDLE;
    chPtr->rxSize = 0u;
}

void test_VwTp_Receive_A1_ClampsZeroT3ToOneTick(void)
{
    VwTp_ChannelType * chPtr = &vwtp_channels[0];
    uint8_t msgRx[6] = { 0xA1u, 0x0Fu, 0x8Au, 0xFFu, 0x00u, 0xFFu };

    chPtr->txState = VWTP_IDLE;
    chPtr->peerIpsTicks = 0u;
    VwTp_Receive(chPtr->cfg.rxId, sizeof(msgRx), msgRx);
    TEST_ASSERT_EQUAL(1u, chPtr->peerIpsTicks);
    chPtr->txState = VWTP_IDLE;
}

void test_VwTp_Tick_DiagIdleArmsAndSendsKeepalive(void)
{
    VwTp_ChannelType * diagCh = NULL;
    uint8_t expectedKeepalive = 0xA3u;

    for (uint32_t i = 0u; i < (sizeof(vwtp_channels) / sizeof(vwtp_channels[0])); i++)
    {
        vwtp_channels[i].txState = VWTP_CONNECT;
        vwtp_channels[i].rxState = VWTP_CONNECT;
        vwtp_channels[i].txDelayTicks = 0u;
        vwtp_channels[i].txFlags.ack = 0u;
        vwtp_channels[i].txFlags.params = 0u;
        vwtp_channels[i].txFlags.brk = 0u;
        vwtp_channels[i].txFlags.keepalive = 0u;
        if (VWTP_DIAG == vwtp_channels[i].cfg.mode)
        {
            diagCh = &vwtp_channels[i];
        }
    }
    TEST_ASSERT_NOT_NULL(diagCh);
    diagCh->cfg.txId = 0x740u;
    diagCh->cfg.rxId = 0x300u;
    diagCh->txState = VWTP_IDLE;
    diagCh->rxState = VWTP_IDLE;
    diagCh->peerIpsTicks = 0u;
    diagCh->idleTicks = VWTP_KEEPALIVE_TICKS;

    Can_Write_ExpectAndReturn(0x740u, 1u, &expectedKeepalive, CAN_OK);
    VwTp_Tick(1u);
    TEST_ASSERT_EQUAL(0u, diagCh->txFlags.keepalive);
    TEST_ASSERT_EQUAL(0u, diagCh->idleTicks);

    diagCh->cfg.txId = 0x200u;
    diagCh->cfg.rxId = 0u;
    diagCh->txState = VWTP_CONNECT;
    diagCh->rxState = VWTP_CONNECT;
}


