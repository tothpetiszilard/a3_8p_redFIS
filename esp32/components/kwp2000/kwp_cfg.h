/* Partial implementation of Keyword Protokoll */

#ifndef KWP2000_CFG_H_
#define KWP2000_CFG_H_

#include "vwtp.h"

#define KWP_TP_OK               (VWTP_OK)
#define KWP_TP_ERR              (VWTP_ERR)

#define KWP_TICK_PERIOD_MS      (10u)
#define KWP_TIMEOUT_1SEC        (1000u / KWP_TICK_PERIOD_MS)
#define KWP_TIMEOUT_5SECS       (5000u / KWP_TICK_PERIOD_MS)
#define KWP_RETRY_DELAY_TICKS   (500u / KWP_TICK_PERIOD_MS)
#define KWP_CLOSE_DELAY_TICKS   (1000u / KWP_TICK_PERIOD_MS)
#define KWP_BUSY_DELAY_TICKS    (200u / KWP_TICK_PERIOD_MS)
#define KWP_KEEPALIVE_TICKS     (2000u / KWP_TICK_PERIOD_MS)
#define KWP_MAX_RCRRP_COUNT     (30u)
#define KWP_MAX_BUSY_RETRIES    (3u)

#define Kwp_ConnectTp(ecuId)    (VwTp_Connect(ecuId))
#define Kwp_DisconnectTp()      (VwTp_Disconnect(1u))
#define Kwp_SendTp(msg)         (VwTp_Send(1u, msg, sizeof(msg)))

#endif

