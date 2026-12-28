// Waveshare ESP32-S3-Touch-LCD-4 V3.0: 480x480 ST7701S RGB565 panel, GT911
// touch and TCA9554 I/O expander. Pins and expander use are from the V3.0
// schematic and Waveshare's demo; the driver is board_st7701_rgb.inc.

// Waveshare's demo shows the image turned 180 degrees from the panel scan.
#define WS_ROTATE_180 1

// Expander: P0 touch reset, P1 backlight enable, P2 LCD reset, P3 SD card CS
// (kept high), P5 buzzer. P4, P6, P7 stay inputs.
#define WS_EXIO_TP_RST 0
#define WS_EXIO_BL 1
#define WS_EXIO_LCD_RST 2
#define WS_EXIO_SD_CS 3
#define WS_EXIO_LATCH BIT(WS_EXIO_SD_CS)
#define WS_EXIO_OUTPUTS (BIT(0) | BIT(1) | BIT(2) | BIT(3) | BIT(5))

// RGB565 data lines in LCD_CAM bit order: B1..B5, G0..G5, R1..R5 on the
// schematic (the panel's R0 and B0 are not connected).
static const uint8_t ws_data_pins[16] = {5,  45, 48, 47, 21, 14, 13, 12,
                                         11, 10, 9,  46, 3,  8,  18, 17};
#define WS_DE 40
#define WS_VSYNC 39
#define WS_HSYNC 38
#define WS_PCLK 41

#include "board_st7701_rgb.inc"

// ST7701S setup lines on GPIOs.
#define WS_SPI_CS 42
#define WS_SPI_SCL 2
#define WS_SPI_SDA 1
static void ws_pin(int n, bool high) { gpio_pin_set(bank(n), n % 32, high); }
static void ws_spi_begin(void) {
  output(WS_SPI_CS, true);
  output(WS_SPI_SCL, false);
  output(WS_SPI_SDA, false);
}
static void ws_spi_lines(bool cs, bool scl, bool sda) {
  ws_pin(WS_SPI_SDA, sda);
  ws_pin(WS_SPI_SCL, scl);
  ws_pin(WS_SPI_CS, cs);
}

// RST on expander P0, INT on GPIO16. INT low through reset selects 0x5d.
#define WS_TP_INT 16
static void board_touch_reset(void) {
  output(WS_TP_INT, false);
  ws_exio_set(WS_EXIO_TP_RST, false);
  k_msleep(15);
  ws_exio_set(WS_EXIO_TP_RST, true);
  k_msleep(60);
  gpio_pin_configure(bank(WS_TP_INT), WS_TP_INT, GPIO_INPUT);
  k_msleep(60);
}
// On/off only: the boost converter enable is an expander pin, not PWM.
static void board_backlight(int pct) { ws_exio_set(WS_EXIO_BL, pct > 0); }
