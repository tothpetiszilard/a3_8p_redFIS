# Audi A3 8P Red FIS Project
<b>This is a project about discovering (reverse-engineering) Audi A3 8P dashboard's Driver Information System and its protocol.</b>

For people who don't know what is DIS or FIS:
https://www.youtube.com/watch?v=bKFak5AGAGo

The goal is to implement a similiar but simpler open-source alternative to the "FIS-Control" or "Polar FIS".<br>
https://fis-control.de/index_en.html<br>
https://www.urotuning.com/products/polar-fis-advanced-multi-function-display-pf-04?variant=8384889323575

<b> Pictures about the current status:</b><br>
<img src="https://github.com/tothpetiszilard/a3_8p_redFIS/blob/main/media/alive.png" alt="picture">
<img src="https://github.com/tothpetiszilard/a3_8p_redFIS/blob/main/media/bt_page.jpg" alt="bt-audio-picture">

## Connections description
https://github.com/tothpetiszilard/a3_8p_redFIS/blob/main/connection.md

## Compatibility:
Selectable in "menuconfig":
- You can use Alternative VWTP CANID if you have RNS-E (Audi navigation with color display) installed and your dashboards part number is "8P0 920 930". Don't select "FIS-Control" in your RNS-E custom firmware in this case. Enter/exit FIS scenarios are a bit buggy.

- You have to use Navigation VWTP CANID if you have dashboard with part number "8P0 920 931". Alternative CANID is not supported by the dash. 

You may select "FIS-Control" in your RNS-E custom firmware in this case, and RedFIS will do the routing of the display data from RNS-E to the Dash - if that last "page" is selected using the Up/Down stalk buttons. This feature can be enabled (or disabled) in the menuconfig.
Default state is enabled, since my car has a navigation with custom firmware and "FIS-Control" option enabled.

## DIS page configurator
The DIS pages (constant label + decoded diag value per row) are compile-time configuration: a generated page table (`esp32/components/dis/dis_generated.h` or `dis_generated_bench.h`) walked by the `dis` core. Each page can carry an *enabler* function - a `bool (void)` deciding whether the page is reachable at runtime - so "special" pages (e.g. gated on the RNS-E connection or on an application condition) appear and disappear automatically.

There are two parallel configurations, selected by the firmware Kconfig option `CONFIG_BENCH_TEST_MODE` (`Dis_Init()` then runs `DashDiag_Init()` or `EngineDiag_Init()` accordingly, so a page table may only use the diag source of its configuration): the **normal** configuration (`project.json` -> `dis_generated.h`, enginediag rows) and the **bench** configuration (`project_bench.json` -> `dis_generated_bench.h`, dashdiag rows). `dis_cfg.h` includes the matching header through the macro.

The graphical configurator runs on the PC and generates those headers:

```sh
cd tools/dis-configurator
python3 -m dis_configurator.cli serve   # open http://127.0.0.1:8224/
```

Edit pages/rows/enablers in the browser (with live dash preview), pick the configuration to edit (Normal / Bench - the target is read from the firmware `sdkconfig` at server startup), then export the matching header back into `esp32/components/dis/`. The CLI can export/validate project files headlessly as well - see `tools/dis-configurator/README.md`.

<i>Brave volunteers are warmly welcomed for testing... :)</i>

Used and helpful sources:<br>
https://docs.google.com/spreadsheets/d/1eirT8LbSRl4j06BpwgsiE4PM_2BGH9UStdWLXwKvHJw/edit#gid=10<br>
https://i-wiki.tech/?post=vw-transport-protocol-20-tp-20-for-can-bus<br>
http://www.orlaus.dk/mercantec/UdvidetHardwareSoftware/Can/OBD2/VW%20Transport%20Protocol%202.0%20(TP%202.0)%20for%20CAN%20bus%20_%20jazdw.pdf<br>
https://github.com/openvehicles/Open-Vehicle-Monitoring-System-3/blob/master/vehicle/OVMS.V3/components/vehicle/docs/VW-TP-2.0.txt<br>

