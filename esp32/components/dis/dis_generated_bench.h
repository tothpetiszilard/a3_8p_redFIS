/* ============================================================================
 * DIS page configuration -- GENERATED, do not edit by hand.
 * Regenerate with the PC-side configurator:
 *   python3 -m dis_configurator.cli serve
 * or from a project file:
 *   python3 -m dis_configurator.cli export project_bench.json -o dis_generated_bench.h
 *
 * Target: esp32 (CONFIG_BENCH_TEST_MODE=y)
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
            .string = "Speed:",
            .len = 6u,
            .ft = DASHAPP_FONT_S,
        },
        .value =
        {
            .mode = DASHAPP_ADD,
            .posX = 36u,
            .posY = 11u,
            .string = "%- 3d C",
            .len = 4u,
            .ft = DASHAPP_FONT_L,
        },
        .diag =
        {
            .src = DIS_DIAG_SRC_DASHDIAG,
            .ch = DASHDIAG_CH_VEHICLESPEED,
            .timeout = 2000u,
        },
    },
    {
        .label =
        {
            .mode = DASHAPP_ADD,
            .posX = 1u,
            .posY = 21u,
            .string = "Coolant:",
            .len = 8u,
            .ft = DASHAPP_FONT_S,
        },
        .value =
        {
            .mode = DASHAPP_ADD,
            .posX = 36u,
            .posY = 21u,
            .string = "%- 3d C",
            .len = 4u,
            .ft = DASHAPP_FONT_L,
        },
        .diag =
        {
            .src = DIS_DIAG_SRC_DASHDIAG,
            .ch = DASHDIAG_CH_COOLANTTEMP,
            .timeout = 10000u,
        },
    },
    {
        .label =
        {
            .mode = DASHAPP_ADD,
            .posX = 1u,
            .posY = 31u,
            .string = "Fuel:",
            .len = 5u,
            .ft = DASHAPP_FONT_S,
        },
        .value =
        {
            .mode = DASHAPP_ADD,
            .posX = 36u,
            .posY = 31u,
            .string = "%- 3d C",
            .len = 4u,
            .ft = DASHAPP_FONT_L,
        },
        .diag =
        {
            .src = DIS_DIAG_SRC_DASHDIAG,
            .ch = DASHDIAG_CH_FUELLEVEL1,
            .timeout = 6000u,
        },
    },
};

static const DisPageType disPages[] =
{
    {
        .name = "Cluster info",
        .enable = NULL,
        .rowCount = 3u,
        .rows = disRows0,
    },
};

#endif //DIS_GENERATED_H_
