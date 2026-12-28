# Bring your own ESP32-S3 display

**You can help without writing code.** If you own a board, [open a board issue](https://github.com/Ivan-Malinovski/shuniu/issues/new?template=display-board.yml) or offer to test in an existing one. A developer can work from your schematic while you verify the result on your hardware.

Only the [Guition JC4827W543 IPS](HARDWARE.md) has been tested. `SHUNIU_BOARD` in `central.sh` selects the receiver board; the default is the Guition. A [keyboard profile](LAYOUTS.md) does not change the display driver. **Do not flash the Guition image to a different board.**

## Start with the schematic

1. Identify the PCB revision and the exact LCD and touch options. A single listing can cover several incompatible variants.
2. Trace the USB data lines. Shuniu needs native USB to the S3. A USB-to-serial bridge alone cannot provide keyboard HID. If there are two ports, identify which one supports native USB.
3. Find the flash and PSRAM sizes, display bus, controller, GPIO assignments and backlight polarity. Check for shared pins and I/O expanders.
4. Identify BOOT and RESET, the recovery method and a known-good original image. Stop before hardware writes if recovery is uncertain.

## For the person writing the port

Start with the smallest change you can test. Keep the existing Guition build as the default. Link the vendor documentation and state the license for any reused code.

| Bring-up step | Current code to inspect | What the owner can verify |
| --- | --- | --- |
| USB and memory | `central.sh`, `receiver/receiver.overlay`, `receiver/receiver.conf` | USB enumerates reliably, including after a cold start. |
| Display | `receiver/board.inc` (interface), `board_jc4827w543.inc`, `panel_regs.inc`, `qspi.inc` | Draw red, green and blue bars and a one-pixel border. Check color order, offsets and orientation. |
| Touch | `receiver/gt911.inc`, `orientation.h`, `digitizer.inc` | Tap the center and each visible edge. Check lift and rotation. Disable gestures the controller cannot report. |
| Layout and capture | `receiver/views.inc`, `tall.inc`, `mirror.inc`, `host/src/protocol.rs` | Text and controls fit. Screenshots match the visible area. |

Add a board file that implements `receiver/board.inc` instead of editing `panel.c`. The Guition driver writes GPIO registers directly. Changing only the pin numbers may be insufficient. Never apply GT911 calibration data from another unit. The current simulator and Rust screenshot decoder assume 480 × 272; a passing simulation does not validate different geometry.

## Ports in progress: Waveshare ESP32-S3-Touch-LCD-4 V3.0 and -4B

**Both untested on hardware.** Build with `SHUNIU_BOARD=waveshare_lcd4 bash central.sh` or `SHUNIU_BOARD=waveshare_lcd4b bash central.sh`. The two boards share `receiver/board_st7701_rgb.inc` and `panel_regs_st7701.inc`; the board files are `board_waveshare_lcd4.inc` and `board_waveshare_lcd4b.inc`, with `waveshare_lcd4.overlay` or `waveshare_lcd4b.overlay` and the shared `waveshare_lcd4.conf`. The two images are not interchangeable.

Common to both:

- 480×480 ST7701 RGB panel streamed from a PSRAM frame buffer at about 40 Hz. The DMA restarts at every vertical blank, so a flash write can disturb one frame.
- The 480×272 interface is centred; touches on the bands above and below are ignored. Display and touch are turned 180 degrees (`WS_ROTATE_180`).
- Both modules have 16 MB of flash. The image uses the Guition's 4 MB layout, so the settings partition sits at the same address on every board and the other 12 MB is unused. A 16 MB layout would move the settings partition; switch before the first flash, or stored bonds and settings are lost.
- Precision touch profiles match only the Guition GT911 configuration; expect them to report unsupported.

LCD-4 V3.0:

- The backlight is on or off only. Brightness settings and the dimmed idle screen have no effect.
- UART0 (GPIO43/44) is wired to the RS485 transceiver, so console output reaches the RS485 terminals.

LCD-4B:

- Native USB is the Type-C port marked **USB-OTG**. The other port is a CH343 USB-to-UART bridge carrying UART0, which gives a console but no keyboard.
- The panel's setup lines and the touch interrupt are on the TCA9554 expander. Setup takes about 3,800 expander writes at boot, with I²C at 400 kHz. The touch interrupt is not wired to the S3; Shuniu polls the GT911.
- The backlight is PWM-dimmed on GPIO4.
- The AXP2101 power manager is left at its defaults. A long press of PWR turns the board off.
- The 180-degree turn follows the LCD-4. Waveshare's 4B demo uses rotation 0, so check orientation first.

Run the [contribution checks](../CONTRIBUTING.md) and state which board configuration they actually built. Synthetic images are never for flashing. Use a private, board-specific build and a recovery plan for hardware checks.

Copy this table into the issue or pull request. Use **pass**, **fail**, **not tested** or **not supported**. Include the commit, PCB revision and host OS.

| Check | Result |
| --- | --- |
| Native USB, cold boot and reconnect | |
| Both halves type; Shift releases correctly across halves | |
| Display edges, rotations and screenshot | |
| Touch down, motion, lift and supported gestures | |
| Typing during full-screen redraws | |
| Sleep and wake on each half | |
| Operation without the companion | |

A successful compile is **build-tested**. A board owner’s report can establish **hardware-tested** status for that revision and the features actually checked. A maintainer does not need to own a second copy.
