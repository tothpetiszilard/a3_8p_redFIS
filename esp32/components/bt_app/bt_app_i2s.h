#ifndef BT_APP_I2S_H_
#define BT_APP_I2S_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "sdkconfig.h"

#if defined(CONFIG_BT_AUDIO_ENABLE) && (1 == CONFIG_BT_AUDIO_ENABLE)
#include "esp_a2dp_api.h"

/* Configure DAC MUTE (XSMT=LOW) and SCK (LOW for PCM5102A internal PLL). */
extern void BtAppI2s_InitPins(void);

/* Allocate I2S0 TX channel on Core 0 (does not enable DMA yet). */
extern void BtAppI2s_Open(void);

/* Update I2S clock/slots from negotiated A2DP codec info (SBC / AAC). */
extern void BtAppI2s_Reconfig(const esp_a2d_mcc_t *mcc);

/* Enable I2S channel and start Core 0 audio writer task + ringbuffer. */
extern void BtAppI2s_Start(void);

/* Mute DAC and disable I2S DMA channel (keeps channel allocated). */
extern void BtAppI2s_Stop(void);

/* Mute DAC, cleanly stop Core 0 audio writer task, and release I2S channel. */
extern void BtAppI2s_Close(void);

/* Control PCM5102A XSMT pin (mute=true -> LOW, mute=false -> HIGH). */
extern void BtAppI2s_SetMute(bool mute);

/* Non-blocking push of decoded PCM bytes from Bluedroid A2DP data callback. */
extern size_t BtAppI2s_WriteData(const uint8_t *data, size_t size);

#endif /* CONFIG_BT_AUDIO_ENABLE */

#endif /* BT_APP_I2S_H_ */
