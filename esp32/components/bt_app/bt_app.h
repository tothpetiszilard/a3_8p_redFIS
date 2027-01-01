/* Classic Bluetooth A2DP Sink + AVRCP Metadata component (Core 0).
 *
 * Public header is intentionally OS- and ESP-IDF-header-free so Core 1
 * components (DIS, enablers) and host-side Ceedling unit tests can consume
 * or mock it directly without pulling in Bluedroid/I2S headers. */

#ifndef BT_APP_H_
#define BT_APP_H_

#include <stdbool.h>
#include <stdint.h>

#define BT_APP_META_STR_MAX   (64u)

typedef enum
{
    BT_APP_PLAYBACK_STOPPED = 0u,
    BT_APP_PLAYBACK_PLAYING = 1u,
    BT_APP_PLAYBACK_PAUSED  = 2u,
} BtApp_PlaybackStateType;

typedef struct
{
    bool connected;
    bool hasMetadata;
    BtApp_PlaybackStateType playback;
    uint32_t revision;
    char title[BT_APP_META_STR_MAX];
    char artist[BT_APP_META_STR_MAX];
    char album[BT_APP_META_STR_MAX];
} BtApp_MetadataType;

/* Initialize Classic BT A2DP Sink/AVRCP and PCM5102A DAC pins on Core 0. */
extern void BtApp_Init(void);

/* Mute DAC and cleanly stop I2S/BT prior to entering ESP32 deep sleep. */
extern void BtApp_PrepareDeepSleep(void);

/* Thread/SMP-safe check used by DIS page enabler (safe to call from Core 1). */
extern bool BtApp_IsMetadataAvailable(void);

/* Thread/SMP-safe snapshot copy of current track metadata (safe from Core 1).
 * Returns true if metadata is currently available. */
extern bool BtApp_GetMetadata(BtApp_MetadataType *out);

#endif /* BT_APP_H_ */
