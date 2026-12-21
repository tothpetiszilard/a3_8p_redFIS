#ifndef CAN_WRAPPER_H
#define CAN_WRAPPER_H

#include "stdint.h"

#define CAN_OK           ((uint8_t)0)
#define CAN_ERR          ((uint8_t)1)

#define CAN_EVT_RX       (1UL << 0u)
#define CAN_EVT_TX_REQ   (1UL << 1u)
#define CAN_EVT_BUS_OFF  (1UL << 2u)
#define CAN_EVT_SHUTDOWN (1UL << 3u)

typedef uint8_t Can_ReturnType;

extern void Can_Init(void);
extern void Can_Receive(void *pvParameters);
extern void Can_ProcessEvents(void);
extern void Can_DeInit(void);
extern Can_ReturnType Can_Write(uint16_t id, uint8_t len, uint8_t * dataPtr);
extern void Can_SetDynamicRxId(uint8_t slot, uint16_t canId);
extern void Can_NotifyTxPending(void);

#endif //CAN_WRAPPER_H
