/* ============================================================================
 * DIS page configuration -- GENERATED, do not edit by hand.
 * Regenerate with the PC-side configurator:
 *   python3 -m dis_configurator.cli serve
 * or from a project file:
 *   python3 -m dis_configurator.cli export project.json -o dis_generated.h
 *
 * Target: esp32 (CONFIG_BENCH_TEST_MODE=y at generation time)
 * ========================================================================= */

#ifndef DIS_GENERATED_H_
#define DIS_GENERATED_H_

static const DisRowType disRows0[] =
{
    {
        .label =
        {
            .mode = DASHAPP_ADD,
            .posX = 1u,
            .posY = 11u,
            .string = "IAT:",
            .len = 4u,
            .ft = DASHAPP_FONT_S,
        },
        .value =
        {
            .mode = DASHAPP_ADD,
            .posX = 24u,
            .posY = 11u,
            .string = "%- 3d C",
            .len = 4u,
            .ft = DASHAPP_FONT_L,
        },
        .diag =
        {
            .src = DIS_DIAG_SRC_ENGINEDIAG,
            .ch = ENGINEDIAG_CH_IATTEMP7,
            .timeout = 2000u,
        },
    },
    {
        .label =
        {
            .mode = DASHAPP_ADD,
            .posX = 1u,
            .posY = 21u,
            .string = "Oil:",
            .len = 4u,
            .ft = DASHAPP_FONT_S,
        },
        .value =
        {
            .mode = DASHAPP_ADD,
            .posX = 24u,
            .posY = 21u,
            .string = "%- 3d C",
            .len = 4u,
            .ft = DASHAPP_FONT_L,
        },
        .diag =
        {
            .src = DIS_DIAG_SRC_ENGINEDIAG,
            .ch = ENGINEDIAG_CH_OILTEMP,
            .timeout = 10000u,
        },
    },
    {
        .label =
        {
            .mode = DASHAPP_ADD,
            .posX = 1u,
            .posY = 31u,
            .string = "EGT:",
            .len = 4u,
            .ft = DASHAPP_FONT_S,
        },
        .value =
        {
            .mode = DASHAPP_ADD,
            .posX = 24u,
            .posY = 31u,
            .string = "%- 3d C",
            .len = 4u,
            .ft = DASHAPP_FONT_L,
        },
        .diag =
        {
            .src = DIS_DIAG_SRC_ENGINEDIAG,
            .ch = ENGINEDIAG_CH_EGTEMP74,
            .timeout = 6000u,
        },
    },
};

static const DisPageType disPages[] =
{
    {
        .name = "Engine temperatures",
        .enable = NULL,
        .rowCount = 3u,
        .rows = disRows0,
    },
};

#endif //DIS_GENERATED_H_
