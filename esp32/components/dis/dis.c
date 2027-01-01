#include "dis.h"
#include "dis_cfg.h"
#include "dis_enablers.h"
#include "stalkButtons.h"
#include <string.h>

typedef enum
{
    DIS_TASK_LABELS,
    DIS_TASK_VALUES,
} DisDspTaskType;

#define DIS_PAGE_NONE (0xFFu)

#if (0 != DIS_CFG_BT_AUDIO_PAGE)
#define DIS_BT_AUDIO_PAGE_IDX      (DIS_CFG_PAGE_COUNT)
#define DIS_BT_AUDIO_ROW_COUNT     (4u)
#define DIS_BT_AUDIO_MAX_LINE_LEN  (13u)
#define DIS_BT_GLYPH_PLAY          (0x69u) /* Small font dec 105: play triangle */
#define DIS_BT_GLYPH_PAUSE         (0x13u) /* Small font 0x13: pause bars */
#define DIS_BT_GLYPH_AUDIO         (0x1Du) /* Small font 0x1D: audio/BT symbol */
#endif

#if (0 != DIS_CFG_NAV_ROUTING)
 #if (0 != DIS_CFG_BT_AUDIO_PAGE)
  #define DIS_NAV_ROUTING_PAGE_IDX ((uint8_t)(DIS_CFG_PAGE_COUNT + 1u))
 #else
  #define DIS_NAV_ROUTING_PAGE_IDX (DIS_CFG_PAGE_COUNT)
 #endif
#endif

static uint8_t actualPage = 0u;
static uint8_t actualRow = 0u;
static DisDspTaskType dspTask = DIS_TASK_LABELS;
static DashApp_ContentType dspBuffer;
static uint8_t diagBuffer[3u];
#if (0 != DIS_CFG_NAV_ROUTING)
static uint8_t wasRoutingActive = 0u;
static uint8_t isRoutingActive = 0u;
#endif
#if (0 != DIS_CFG_BT_AUDIO_PAGE)
static uint8_t wasBtAudioActive = 0u;
static uint8_t btHasDrawn = 0u;
static uint8_t btDrawRow = 0u;
static uint32_t btRenderedRev = 0u;
static BtApp_MetadataType btMetaCache;
#endif
#if (1 == DIS_CFG_RESET_EXIT_ENTER)
static uint8_t exited = 0u;
#endif

static void Dis_CreateStrings(DashApp_ContentType * out, const DashApp_ContentType * const row, uint8_t * data);
static void Dis_HandleDisplay(void);
static Diag_ReturnType Dis_GetDiagData(const DisDiagRefType * const ref);
static bool Dis_PageEnabled(const uint8_t pageIdx);
static void Dis_Navigate(const int8_t direction);
static void Dis_RecoverPage(void);
#if (0 != DIS_CFG_BT_AUDIO_PAGE) || (0 != DIS_CFG_NAV_ROUTING)
static void Dis_RecoverPrevPage(const uint8_t fromPage);
#endif
static uint8_t Dis_StepPage(const uint8_t page, const int8_t direction, const uint8_t total);
static uint8_t Dis_TotalPages(void);
#if (0 != DIS_CFG_BT_AUDIO_PAGE)
static void Dis_HandleBtAudioDisplay(void);
static uint8_t Dis_SanitizeText(char *dst, uint8_t maxChars, const char *src);
#endif

void Dis_Init(void)
{
    actualPage = 0u;
    actualRow = 0u;
    dspTask = DIS_TASK_LABELS;
    #if (0 != DIS_CFG_NAV_ROUTING)
    wasRoutingActive = 0u;
    isRoutingActive = 0u;
    #endif
    #if (0 != DIS_CFG_BT_AUDIO_PAGE)
    wasBtAudioActive = 0u;
    btHasDrawn = 0u;
    btDrawRow = 0u;
    btRenderedRev = 0u;
    memset(&btMetaCache, 0, sizeof(btMetaCache));
    #endif
    #if (1 == DIS_CFG_RESET_EXIT_ENTER)
    exited = 0u;
    #endif
    #if (1 == CONFIG_BENCH_TEST_MODE)
    DashDiag_Init();
    #else
    EngineDiag_Init();
    #endif
}

void Dis_HandleInput(void)
{
    const DashApp_ReturnType dashStatus = DashApp_GetStatus();
    const StalkButtons_Type buttons = StalkButtons_Get();

    if (DASHAPP_ERR != dashStatus)
    {
        if (STALKBUTTONS_UP == buttons)
        {
            Dis_Navigate(1);
        }
        else if (STALKBUTTONS_DOWN == buttons)
        {
            Dis_Navigate(-1);
        }
        #if (1 == DIS_CFG_RESET_EXIT_ENTER)
        else if (STALKBUTTONS_RESET == buttons)
        {
            if (0u == exited)
            {
                if (DASHAPP_OK == DashApp_Exit())
                {
                    exited = 1u;
                    actualRow = 0u;
                }
            }
            else
            {
                if (DASHAPP_OK == DashApp_Enter())
                {
                    exited = 0u;
                }
            }
        }
        #endif
        else
        {
            // Don't change the page
        }
    }
    else
    {
        #if (0 != DIS_CFG_NAV_ROUTING)
        // Dashboard is not available, report it to Nav also
        (void)NavApp_Pause();
        #endif //DIS_CFG_NAV_ROUTING
    }
}

void Dis_StepDisplay(void)
{
    const DashApp_ReturnType dashStatus = DashApp_GetStatus();

    if (DASHAPP_OK == dashStatus)
    {
        #if (0 != DIS_CFG_NAV_ROUTING)
        if (DIS_NAV_ROUTING_PAGE_IDX == actualPage)
        {
            if (Dis_PageEnabled(actualPage))
            {
                #if (0 != DIS_CFG_BT_AUDIO_PAGE)
                wasBtAudioActive = 0u;
                btHasDrawn = 0u;
                #endif
                if (0u == isRoutingActive)
                {
                    if (DASHAPP_OK == DashApp_ClearScreen())
                    {
                        isRoutingActive = 1u;
                    }
                }
                else if (wasRoutingActive != isRoutingActive)
                {
                    (void)NavApp_Continue();
                    wasRoutingActive = isRoutingActive;
                }
                else
                {
                    /* Routing active and displayed */
                }
                return;
            }
            Dis_RecoverPrevPage(DIS_NAV_ROUTING_PAGE_IDX);
            if (DIS_NAV_ROUTING_PAGE_IDX == actualPage)
            {
                return;
            }
        }

        isRoutingActive = 0u;
        if (wasRoutingActive != isRoutingActive)
        {
            if ((NAVAPP_OK == NavApp_Pause()) || (NAVAPP_BUSY != NavApp_GetStatus()))
            {
                if (DASHAPP_OK == DashApp_ClearScreen())
                {
                    wasRoutingActive = isRoutingActive;
                }
            }
            return;
        }
        #endif //DIS_CFG_NAV_ROUTING

        #if (0 != DIS_CFG_BT_AUDIO_PAGE)
        if (DIS_BT_AUDIO_PAGE_IDX == actualPage)
        {
            if (Dis_PageEnabled(actualPage))
            {
                Dis_HandleBtAudioDisplay();
                return;
            }
            Dis_RecoverPrevPage(DIS_BT_AUDIO_PAGE_IDX);
            if (actualPage >= DIS_CFG_PAGE_COUNT)
            {
                return;
            }
        }

        if (0u != wasBtAudioActive)
        {
            if (DASHAPP_OK == DashApp_ClearScreen())
            {
                wasBtAudioActive = 0u;
                btHasDrawn = 0u;
                actualRow = 0u;
                dspTask = DIS_TASK_LABELS;
            }
            return;
        }
        #endif //DIS_CFG_BT_AUDIO_PAGE

        if (Dis_PageEnabled(actualPage))
        {
            Dis_HandleDisplay();
        }
        else
        {
            /* The selected page got disabled by its enabler */
            Dis_RecoverPage();
        }
    }
    else if (DASHAPP_PAUSE == dashStatus)
    {
        #if (0 != DIS_CFG_NAV_ROUTING)
        if (0u != isRoutingActive)
        {
            if ((NAVAPP_OK == NavApp_Pause()) || (NAVAPP_BUSY != NavApp_GetStatus()))
            {
                isRoutingActive = 0u;
                wasRoutingActive = isRoutingActive;
            }
        }
        #endif //DIS_CFG_NAV_ROUTING
        #if (0 != DIS_CFG_BT_AUDIO_PAGE)
        btHasDrawn = 0u;
        btDrawRow = 0u;
        #endif //DIS_CFG_BT_AUDIO_PAGE
    }
    else if (DASHAPP_ERR == dashStatus)
    {
        dspTask = DIS_TASK_LABELS;
        actualRow = 0u;
        #if (0 != DIS_CFG_BT_AUDIO_PAGE)
        btHasDrawn = 0u;
        btDrawRow = 0u;
        #endif //DIS_CFG_BT_AUDIO_PAGE
    }
    else
    {
        /* A command is in progress */
    }
}

void Dis_Cyclic(void *pvParameters)
{
    (void)pvParameters;
    Dis_HandleInput();
    Dis_StepDisplay();
}

static uint8_t Dis_TotalPages(void)
{
    uint8_t total = DIS_CFG_PAGE_COUNT;
    #if (0 != DIS_CFG_BT_AUDIO_PAGE)
    total++;
    #endif
    #if (0 != DIS_CFG_NAV_ROUTING)
    /* The routing page is the last virtual page */
    total++;
    #endif
    return total;
}

static bool Dis_PageEnabled(const uint8_t pageIdx)
{
    bool enabled = true;

    if (pageIdx < DIS_CFG_PAGE_COUNT)
    {
        const DisEnablerFnType enable = DIS_CFG_PAGE_TABLE[pageIdx].enable;
        enabled = (NULL == enable) ? true : enable();
    }
    #if (0 != DIS_CFG_BT_AUDIO_PAGE)
    else if (DIS_BT_AUDIO_PAGE_IDX == pageIdx)
    {
        const DisEnablerFnType enable = DIS_CFG_BT_AUDIO_ENABLER;
        enabled = (NULL == enable) ? true : enable();
    }
    #endif
    #if (0 != DIS_CFG_NAV_ROUTING)
    else if (DIS_NAV_ROUTING_PAGE_IDX == pageIdx)
    {
        const DisEnablerFnType enable = DIS_CFG_NAV_ROUTING_ENABLER;
        enabled = (NULL == enable) ? true : enable();
    }
    #endif

    return enabled;
}

static uint8_t Dis_StepPage(const uint8_t page, const int8_t direction, const uint8_t total)
{
    int stepped = (int)page + direction;
    #if (0 != DIS_CFG_NAV_WRAP)
    stepped = ((stepped % (int)total) + (int)total) % (int)total;
    #endif

    return ((stepped >= 0) && (stepped < (int)total)) ? (uint8_t)stepped : DIS_PAGE_NONE;
}

static void Dis_Navigate(const int8_t direction)
{
    const uint8_t total = Dis_TotalPages();
    uint8_t page = actualPage;
    bool found = false;
    uint8_t scanned = 0u;

    while ((scanned < total) && (!found))
    {
        scanned++;
        const uint8_t next = Dis_StepPage(page, direction, total);
        if (DIS_PAGE_NONE == next)
        {
            break;
        }
        page = next;
        found = Dis_PageEnabled(page);
    }

    if (found)
    {
        actualPage = page;
        actualRow = 0u;
    }
}

static void Dis_RecoverPage(void)
{
    const uint8_t total = Dis_TotalPages();
    uint8_t page = actualPage;
    bool found = false;
    uint8_t scanned = 0u;

    while ((scanned < total) && (!found))
    {
        scanned++;
        page = Dis_StepPage(page, 1, total);
        if (DIS_PAGE_NONE == page)
        {
            page = 0u;
        }
        found = Dis_PageEnabled(page);
    }

    if (found)
    {
        actualPage = page;
        actualRow = 0u;
    }
}

#if (0 != DIS_CFG_BT_AUDIO_PAGE) || (0 != DIS_CFG_NAV_ROUTING)
static void Dis_RecoverPrevPage(const uint8_t fromPage)
{
    uint8_t page = fromPage;

    /* Prefer the last enabled page before the disabled virtual page. */
    while (page > 0u)
    {
        page--;
        if (Dis_PageEnabled(page))
        {
            actualPage = page;
            actualRow = 0u;
            dspTask = DIS_TASK_LABELS;
            return;
        }
    }

    Dis_RecoverPage();
}
#endif

static void Dis_HandleDisplay(void)
{
    const DashApp_ReturnType status = DashApp_GetStatus();
    const DisPageType * const pagePtr = &DIS_CFG_PAGE_TABLE[actualPage];

    if (DASHAPP_OK == status)
    {
        /* Display is ready */
        switch (dspTask)
        {
            case DIS_TASK_LABELS:
                if (actualRow < pagePtr->rowCount)
                {
                    // Send constant labels
                    if (DASHAPP_OK == DashApp_Print(&pagePtr->rows[actualRow].label))
                    {
                        actualRow++;
                    }
                }
                else
                {
                    actualRow = 0u;
                    dspTask = DIS_TASK_VALUES;
                }
                break;
            case DIS_TASK_VALUES:
                if (actualRow < pagePtr->rowCount)
                {
                    // Create strings from diag data
                    if (DIAG_OK == Dis_GetDiagData(&pagePtr->rows[actualRow].diag))
                    {
                        Dis_CreateStrings(&dspBuffer, &pagePtr->rows[actualRow].value, diagBuffer);
                        // Send values
                        if (DASHAPP_OK == DashApp_Print(&dspBuffer))
                        {
                            actualRow++;
                        }
                    }
                }
                else
                {
                    actualRow = 0u;
                    dspTask = DIS_TASK_LABELS;
                }
                break;
            default:
                break;
        }
    }
    else if (DASHAPP_ERR == status)
    {
        dspTask = DIS_TASK_LABELS;
        actualRow = 0u;
        /* Display is not available */
    }
    else
    {
        /* A command is in progress */
    }
}

static Diag_ReturnType Dis_GetDiagData(const DisDiagRefType * const ref)
{
    Diag_ReturnType result;

    if (DIS_DIAG_SRC_DASHDIAG == ref->src)
    {
        result = DashDiag_GetChData((DashDiag_ChannelIdType)ref->ch, diagBuffer, ref->timeout);
    }
    else
    {
        result = EngineDiag_GetChData((EngineDiag_ChannelIdType)ref->ch, diagBuffer, ref->timeout);
    }

    return result;
}

static void Dis_CreateStrings(DashApp_ContentType * out, const DashApp_ContentType * const row, uint8_t * data)
{
    out->ft = row->ft;
    out->posX = row->posX;
    out->posY = row->posY;
    out->mode = row->mode;
    out->len = Dis_DecodeFrame(out->string, data);
}

#if (0 != DIS_CFG_BT_AUDIO_PAGE)
static char Dis_MapUnicodeToAscii(uint32_t cp)
{
    if (((cp >= 0x00C0u) && (cp <= 0x00C5u)) || (0x0100u == cp) || (0x0102u == cp) || (0x0104u == cp)) { return 'A'; }
    if (((cp >= 0x00E0u) && (cp <= 0x00E5u)) || (0x0101u == cp) || (0x0103u == cp) || (0x0105u == cp)) { return 'a'; }
    if ((0x00C7u == cp) || (0x0106u == cp) || (0x010Cu == cp)) { return 'C'; }
    if ((0x00E7u == cp) || (0x0107u == cp) || (0x010Du == cp)) { return 'c'; }
    if (((cp >= 0x00C8u) && (cp <= 0x00CBu)) || (0x0112u == cp) || (0x0118u == cp) || (0x011Au == cp)) { return 'E'; }
    if (((cp >= 0x00E8u) && (cp <= 0x00EBu)) || (0x0113u == cp) || (0x0119u == cp) || (0x011Bu == cp)) { return 'e'; }
    if (((cp >= 0x00CCu) && (cp <= 0x00CFu)) || (0x012Au == cp)) { return 'I'; }
    if (((cp >= 0x00ECu) && (cp <= 0x00EFu)) || (0x012Bu == cp)) { return 'i'; }
    if ((0x00D1u == cp) || (0x0143u == cp) || (0x0147u == cp)) { return 'N'; }
    if ((0x00F1u == cp) || (0x0144u == cp) || (0x0148u == cp)) { return 'n'; }
    if (((cp >= 0x00D2u) && (cp <= 0x00D6u)) || (0x00D8u == cp) || (0x0150u == cp)) { return 'O'; }
    if (((cp >= 0x00F2u) && (cp <= 0x00F6u)) || (0x00F8u == cp) || (0x0151u == cp)) { return 'o'; }
    if ((0x015Au == cp) || (0x0160u == cp)) { return 'S'; }
    if ((0x00DFu == cp) || (0x015Bu == cp) || (0x0161u == cp)) { return 's'; }
    if (((cp >= 0x00D9u) && (cp <= 0x00DCu)) || (0x016Au == cp) || (0x0170u == cp)) { return 'U'; }
    if (((cp >= 0x00F9u) && (cp <= 0x00FCu)) || (0x016Bu == cp) || (0x0171u == cp)) { return 'u'; }
    if (0x00DDu == cp) { return 'Y'; }
    if ((0x00FDu == cp) || (0x00FFu == cp)) { return 'y'; }
    if ((0x0179u == cp) || (0x017Bu == cp) || (0x017Du == cp)) { return 'Z'; }
    if ((0x017Au == cp) || (0x017Cu == cp) || (0x017Eu == cp)) { return 'z'; }
    if ((0x2013u == cp) || (0x2014u == cp)) { return '-'; }
    if ((0x2018u == cp) || (0x2019u == cp)) { return '\''; }
    if ((0x201Cu == cp) || (0x201Du == cp)) { return '"'; }
    if (0x2026u == cp) { return '.'; }
    return '\0';
}

/* Convert UTF-8 AVRCP metadata into VAG FIS font S printable ASCII (0x20..0x7A). */
static uint8_t Dis_SanitizeText(char *dst, uint8_t maxChars, const char *src)
{
    uint8_t outLen = 0u;
    const uint8_t *p = (const uint8_t *)src;

    if ((NULL == dst) || (0u == maxChars))
    {
        return 0u;
    }

    if (NULL == src)
    {
        dst[0] = '\0';
        return 0u;
    }

    while (('\0' != *p) && (outLen < maxChars))
    {
        char mapped = '\0';
        const uint8_t b0 = *p;

        if ((b0 >= 0x20u) && (b0 <= 0x7Au))
        {
            mapped = (char)b0;
            p++;
        }
        else if ('{' == b0) { mapped = '('; p++; }
        else if ('}' == b0) { mapped = ')'; p++; }
        else if ('|' == b0) { mapped = '/'; p++; }
        else if ('~' == b0) { mapped = '-'; p++; }
        else if (((b0 & 0xE0u) == 0xC0u) && (0u != p[1]))
        {
            const uint32_t cp = (((uint32_t)(b0 & 0x1Fu)) << 6u) | (uint32_t)(p[1] & 0x3Fu);
            mapped = Dis_MapUnicodeToAscii(cp);
            p += 2u;
        }
        else if (((b0 & 0xF0u) == 0xE0u) && (0u != p[1]) && (0u != p[2]))
        {
            const uint32_t cp = (((uint32_t)(b0 & 0x0Fu)) << 12u)
                              | (((uint32_t)(p[1] & 0x3Fu)) << 6u)
                              | (uint32_t)(p[2] & 0x3Fu);
            mapped = Dis_MapUnicodeToAscii(cp);
            p += 3u;
        }
        else if (((b0 & 0xF8u) == 0xF0u) && (0u != p[1]) && (0u != p[2]) && (0u != p[3]))
        {
            p += 4u;
        }
        else
        {
            p++;
        }

        if ('\0' != mapped)
        {
            /* Skip leading spaces (e.g. after stripping leading emojis) */
            if ((0u == outLen) && (' ' == mapped))
            {
                continue;
            }
            dst[outLen++] = mapped;
        }
    }

    while ((outLen > 0u) && (' ' == dst[outLen - 1u]))
    {
        outLen--;
    }
    dst[outLen] = '\0';
    return outLen;
}

static void Dis_HandleBtAudioDisplay(void)
{
    static const uint8_t btRowPosY[DIS_BT_AUDIO_ROW_COUNT] = { 3u, 14u, 25u, 36u };
    BtApp_MetadataType meta;

    if (!BtApp_GetMetadata(&meta))
    {
        Dis_RecoverPrevPage(DIS_BT_AUDIO_PAGE_IDX);
        return;
    }

    if ((0u == wasBtAudioActive) || (0u == btHasDrawn) || (meta.revision != btRenderedRev))
    {
        if (DASHAPP_OK == DashApp_ClearScreen())
        {
            wasBtAudioActive = 1u;
            btMetaCache = meta;
            btRenderedRev = meta.revision;
            btHasDrawn = 1u;
            btDrawRow = 0u;
        }
        return;
    }

    while (btDrawRow < DIS_BT_AUDIO_ROW_COUNT)
    {
        dspBuffer.ft = DASHAPP_FONT_S;
        dspBuffer.posX = 1u;
        dspBuffer.posY = btRowPosY[btDrawRow];

        if (0u == btDrawRow)
        {
            uint8_t glyph = DIS_BT_GLYPH_AUDIO;
            if (BT_APP_PLAYBACK_PLAYING == btMetaCache.playback)
            {
                glyph = DIS_BT_GLYPH_PLAY;
            }
            else if (BT_APP_PLAYBACK_PAUSED == btMetaCache.playback)
            {
                glyph = DIS_BT_GLYPH_PAUSE;
            }
            /* Send raw VAG ROM glyph code so DashApp_FixASCII does not remap 0x69 ('i'). */
            dspBuffer.mode = DASHAPP_ADD_RAW;
            dspBuffer.string[0] = (char)glyph;
            dspBuffer.string[1] = '\0';
            dspBuffer.len = 1u;
        }
        else
        {
            const char *srcText = "";
            if (1u == btDrawRow)
            {
                srcText = btMetaCache.title;
            }
            else if (2u == btDrawRow)
            {
                srcText = btMetaCache.artist;
            }
            else
            {
                srcText = btMetaCache.album;
            }
            dspBuffer.mode = DASHAPP_ADD;
            dspBuffer.len = Dis_SanitizeText(dspBuffer.string, DIS_BT_AUDIO_MAX_LINE_LEN, srcText);
        }

        if (0u == dspBuffer.len)
        {
            btDrawRow++;
            continue;
        }

        if (DASHAPP_OK == DashApp_Print(&dspBuffer))
        {
            btDrawRow++;
        }
        break;
    }
}
#endif //DIS_CFG_BT_AUDIO_PAGE