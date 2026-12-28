// Waveshare ESP32-S3-Touch-LCD-4B: 480x480 ST7701 RGB565 panel, GT911 touch,
// TCA9554 I/O expander and AXP2101 power manager. Pins and expander use are
// from the 4B schematic and Waveshare's demo pin_config.h; the driver is
// board_st7701_rgb.inc. The AXP2101's default DCDC1 rail powers the module,
// panel and backlight, and Waveshare's display demo leaves it unconfigured, so
// this file does not touch it.
#ifndef SHUNIU_HOST_TEST
#include <zephyr/drivers/pwm.h>
#endif

// Not yet checked on hardware: Waveshare's demo uses rotation 0, but the LCD-4
// needed the 180-degree turn. Keep the two boards alike until a unit decides.
#ifndef WS_ROTATE_180
#define WS_ROTATE_180 1
#endif

// Expander: P0 LCD CS, P1 LCD SDA, P2 LCD SCL, P3 speaker amplifier enable
// (kept low), P4 power-key sense (input), P5 touch reset, P6 touch INT
// (output only during the touch reset), P7 LCD reset. Touch and LCD stay in
// reset until their start-up sequences.
#define WS_EXIO_LCD_CS 0
#define WS_EXIO_LCD_SDA 1
#define WS_EXIO_LCD_SCL 2
#define WS_EXIO_AMP 3
#define WS_EXIO_TP_RST 5
#define WS_EXIO_TP_INT 6
#define WS_EXIO_LCD_RST 7
#define WS_EXIO_LATCH BIT(WS_EXIO_LCD_CS)
#define WS_EXIO_OUTPUTS                                                        \
  (BIT(WS_EXIO_LCD_CS) | BIT(WS_EXIO_LCD_SDA) | BIT(WS_EXIO_LCD_SCL) |         \
   BIT(WS_EXIO_AMP) | BIT(WS_EXIO_TP_RST) | BIT(WS_EXIO_LCD_RST))

// RGB565 data lines in LCD_CAM bit order: B1..B5, G0..G5, R1..R5 on the
// schematic (the panel's R0 and B0 are not connected).
static const uint8_t ws_data_pins[16] = {40, 41, 42, 2,  1,  21, 8,  18,
                                         45, 38, 39, 10, 11, 12, 13, 14};
#define WS_DE 17
#define WS_VSYNC 3
#define WS_HSYNC 46
#define WS_PCLK 9

#include "board_st7701_rgb.inc"

// ST7701 setup lines on the expander: one register write per edge, skipped
// when nothing changes. About 3,800 writes at boot; the overlay runs the bus
// at 400 kHz to keep that well under a second.
static void ws_spi_begin(void) {}  // the start-up latch holds CS high
static void ws_spi_lines(bool cs, bool scl, bool sda) {
  uint8_t v = ws_exio & ~(BIT(WS_EXIO_LCD_CS) | BIT(WS_EXIO_LCD_SCL) | BIT(WS_EXIO_LCD_SDA));
  v |= (cs ? BIT(WS_EXIO_LCD_CS) : 0) | (scl ? BIT(WS_EXIO_LCD_SCL) : 0) |
       (sda ? BIT(WS_EXIO_LCD_SDA) : 0);
  if (v == ws_exio) return;
  ws_exio = v;
  ws_exio_write();
}

// RST on expander P5, INT on expander P6. INT low through reset selects 0x5d.
// panel.c polls the GT911, so INT is released to an input afterwards.
static void ws_exio_output(int bit, bool output) {
  ws_exio_dir = output ? (ws_exio_dir & ~BIT(bit)) : (ws_exio_dir | BIT(bit));
  ws_exio_write_dir();
}
static void board_touch_reset(void) {
  ws_exio_set(WS_EXIO_TP_INT, false);
  ws_exio_output(WS_EXIO_TP_INT, true);
  ws_exio_set(WS_EXIO_TP_RST, false);
  k_msleep(15);
  ws_exio_set(WS_EXIO_TP_RST, true);
  k_msleep(60);
  ws_exio_output(WS_EXIO_TP_INT, false);
  k_msleep(60);
}

// GPIO4 PWM into the AP3032 boost converter's CTRL pin: real dimming.
static void board_backlight(int pct) {
  const struct device *dev = DEVICE_DT_GET(DT_NODELABEL(ledc0));
  if (!device_is_ready(dev) ||
      pwm_set(dev, 0, PWM_USEC(500), PWM_USEC(5) * pct, 0)) {
    output(4, pct > 0);
  }
}
