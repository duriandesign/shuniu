// Waveshare ESP32-S3-Touch-LCD-4 V3.0: 480x480 ST7701S RGB565 panel, GT911
// touch and TCA9554 I/O expander. Implements the interface in board.inc.
//
// The panel has no frame memory, so LCD_CAM streams a full RGB565 frame from
// PSRAM by GDMA, continuously. board_write() converts dirty windows of the
// shared 480x272 palette image into that frame. The 480x272 interface is
// centred, with 104-row bands above and below. The DMA restarts at every
// vertical blank (as ESP-IDF's CONFIG_LCD_RGB_RESTART_IN_VSYNC does), so a
// PSRAM stall during a flash write disturbs at most one frame.
//
// Sequence follows ESP-IDF v5.3.1 esp_lcd_panel_rgb.c (Apache-2.0); pins,
// timing and expander use are from the V3.0 schematic and Waveshare's demo.
#ifndef SHUNIU_HOST_TEST  // test_waveshare.c stubs the hardware instead
#include <esp32s3/rom/cache.h>
#include <esp_private/periph_ctrl.h>
#include <esp_rom_gpio.h>
#include <hal/dma_types.h>
#include <hal/gdma_ll.h>
#include <hal/gdma_types.h>
#include <hal/lcd_ll.h>
#include <soc/gdma_channel.h>
#include <soc/gpio_sig_map.h>
#include <soc/periph_defs.h>
#include <zephyr/drivers/interrupt_controller/intc_esp32.h>
BUILD_ASSERT(IS_ENABLED(CONFIG_ESP_SPIRAM), "the frame buffer needs PSRAM");
#define WS_FB_SECTION __attribute__((section(".ext_ram_noinit.shuniu_fb")))
#else
#define WS_FB_SECTION
#endif
// Defined in panel.c after this file; declared here for board_touch_map().
static unsigned gt_factor;
static uint8_t gt_raw[41];

// Waveshare's demo shows the image turned 180 degrees from the panel scan.
// Display and touch flip together.
#ifndef WS_ROTATE_180
#define WS_ROTATE_180 1
#endif
#define WS_SIZE 480
#define WS_TOP ((WS_SIZE - 272) / 2)

static const struct device *bank(int n) {
  return n < 32 ? DEVICE_DT_GET(DT_NODELABEL(gpio0))
                : DEVICE_DT_GET(DT_NODELABEL(gpio1));
}
static void output(int n, bool high) {
  gpio_pin_configure(bank(n), n % 32,
                     high ? GPIO_OUTPUT_HIGH : GPIO_OUTPUT_LOW);
}
static void ws_pin(int n, bool high) { gpio_pin_set(bank(n), n % 32, high); }

// TCA9554 at 0x20 on the shared I2C bus. P0 touch reset, P1 backlight enable,
// P2 LCD reset, P3 SD card CS (kept high), P5 buzzer. P4, P6, P7 stay inputs.
#define WS_EXIO_ADDR 0x20
#define WS_EXIO_TP_RST 0
#define WS_EXIO_BL 1
#define WS_EXIO_LCD_RST 2
#define WS_EXIO_SD_CS 3
static uint8_t ws_exio = BIT(WS_EXIO_SD_CS);
static int ws_exio_write(void) {
  uint8_t msg[] = {0x01, ws_exio};
  return i2c_write(bus, msg, sizeof msg, WS_EXIO_ADDR);
}
static void ws_exio_set(int bit, bool high) {
  ws_exio = high ? (ws_exio | BIT(bit)) : (ws_exio & ~BIT(bit));
  ws_exio_write();
}
static bool ws_exio_init(void) {
  // Set the output latch before switching the pins to outputs.
  uint8_t config[] = {0x03, (uint8_t)~(BIT(0) | BIT(1) | BIT(2) | BIT(3) | BIT(5))};
  return device_is_ready(bus) && !ws_exio_write() &&
         !i2c_write(bus, config, sizeof config, WS_EXIO_ADDR);
}

// ST7701S setup: 3-wire, 9-bit SPI (D/C bit first), mode 0, bit-banged.
#define WS_SPI_CS 42
#define WS_SPI_SCL 2
#define WS_SPI_SDA 1
static void ws_spi9(bool data, uint8_t v) {
  unsigned word = (data ? 0x100u : 0) | v;
  for (int i = 8; i >= 0; i--) {
    ws_pin(WS_SPI_SDA, word & BIT(i));
    ws_pin(WS_SPI_SCL, true);
    ws_pin(WS_SPI_SCL, false);
  }
}
static void ws_command(uint8_t cmd, const uint8_t *data, unsigned len) {
  ws_pin(WS_SPI_CS, false);
  ws_spi9(false, cmd);
  for (unsigned i = 0; i < len; i++) ws_spi9(true, data[i]);
  ws_pin(WS_SPI_CS, true);
}
static void ws_panel_setup(void) {
  static const struct {
    uint8_t cmd, len, data[16];
  } ops[] = {
#include "panel_regs_st7701.inc"
  };
  output(WS_SPI_CS, true);
  output(WS_SPI_SCL, false);
  output(WS_SPI_SDA, false);
  for (size_t i = 0; i < ARRAY_SIZE(ops); i++) ws_command(ops[i].cmd, ops[i].data, ops[i].len);
  ws_command(0x11, NULL, 0);
  k_msleep(120);
  ws_command(0x29, NULL, 0);
}

// Frame buffer in PSRAM, scanned out by GDMA. 120 descriptors of four rows.
#define WS_ROW_BYTES (WS_SIZE * 2)
#define WS_CHUNK (4 * WS_ROW_BYTES)
#define WS_NODES (WS_SIZE / 4)
#define WS_DMA_CH 4
// LCD FIFO depth plus one holding register: pixels already sent at a restart.
#define WS_PRESERVE_BYTES ((LCD_LL_FIFO_DEPTH + 1) * 2)
static uint16_t ws_fb[WS_SIZE * WS_SIZE] __aligned(64) WS_FB_SECTION;
static dma_descriptor_t ws_nodes[WS_NODES] __aligned(4);
static dma_descriptor_t ws_restart __aligned(4);
static void ws_vsync_isr(void *arg) {
  ARG_UNUSED(arg);
  uint32_t status = lcd_ll_get_interrupt_status(&LCD_CAM);
  lcd_ll_clear_interrupt_status(&LCD_CAM, status);
  if (status & LCD_LL_EVENT_VSYNC_END) {
    gdma_ll_tx_reset_channel(&GDMA, WS_DMA_CH);
    gdma_ll_tx_set_desc_addr(&GDMA, WS_DMA_CH, (uint32_t)(uintptr_t)&ws_restart);
    gdma_ll_tx_start(&GDMA, WS_DMA_CH);
  }
}
// RGB565 data lines in LCD_CAM bit order: B1..B5, G0..G5, R1..R5 on the
// schematic (the panel's R0 and B0 are not connected).
static const uint8_t ws_data_pins[16] = {5,  45, 48, 47, 21, 14, 13, 12,
                                         11, 10, 9,  46, 3,  8,  18, 17};
#define WS_DE 40
#define WS_VSYNC 39
#define WS_HSYNC 38
#define WS_PCLK 41
static void ws_route(int pin, int signal) {
  output(pin, false);
  esp_rom_gpio_connect_out_signal(pin, signal, false, false);
}
static void ws_rgb_start(void) {
  for (int i = 0; i < WS_NODES; i++) {
    ws_nodes[i].dw0.size = WS_CHUNK;
    ws_nodes[i].dw0.length = WS_CHUNK;
    ws_nodes[i].dw0.suc_eof = i == WS_NODES - 1;
    ws_nodes[i].dw0.owner = DMA_DESCRIPTOR_BUFFER_OWNER_DMA;
    ws_nodes[i].buffer = (uint8_t *)ws_fb + i * WS_CHUNK;
    ws_nodes[i].next = &ws_nodes[(i + 1) % WS_NODES];
  }
  ws_restart = ws_nodes[0];
  ws_restart.buffer = (uint8_t *)ws_restart.buffer + WS_PRESERVE_BYTES;
  ws_restart.dw0.size -= WS_PRESERVE_BYTES;
  ws_restart.dw0.length -= WS_PRESERVE_BYTES;

  periph_module_enable(PERIPH_GDMA_MODULE);
  gdma_ll_enable_clock(&GDMA, true);
  gdma_ll_tx_reset_channel(&GDMA, WS_DMA_CH);
  gdma_ll_tx_connect_to_periph(&GDMA, WS_DMA_CH, GDMA_TRIG_PERIPH_LCD, SOC_GDMA_TRIG_PERIPH_LCD0);
  gdma_ll_tx_enable_owner_check(&GDMA, WS_DMA_CH, false);
  gdma_ll_tx_enable_auto_write_back(&GDMA, WS_DMA_CH, false);
  gdma_ll_tx_enable_data_burst(&GDMA, WS_DMA_CH, true);
  gdma_ll_tx_enable_descriptor_burst(&GDMA, WS_DMA_CH, true);
  gdma_ll_tx_set_block_size_psram(&GDMA, WS_DMA_CH, GDMA_LL_EXT_MEM_BK_SIZE_64B);

  periph_module_enable(PERIPH_LCD_CAM_MODULE);
  lcd_cam_dev_t *lcd = &LCD_CAM;
  lcd_ll_enable_clock(lcd, true);
  // 160 MHz / 2 / 7 = 11.43 MHz pixel clock, about 40 frames per second.
  // Waveshare's demo uses 12 MHz; this is the nearest integer division.
  lcd_ll_select_clk_src(lcd, LCD_CLK_SRC_PLL160M);
  lcd_ll_set_group_clock_coeff(lcd, 2, 0, 0);
  lcd_ll_set_pixel_clock_prescale(lcd, 7);
  lcd_ll_fifo_reset(lcd);
  lcd_ll_reset(lcd);
  lcd_ll_enable_interrupt(lcd, LCD_LL_EVENT_VSYNC_END, false);
  lcd_ll_clear_interrupt_status(lcd, UINT32_MAX);
  for (int i = 0; i < 16; i++) ws_route(ws_data_pins[i], LCD_DATA_OUT0_IDX + i);
  ws_route(WS_HSYNC, LCD_H_SYNC_IDX);
  ws_route(WS_VSYNC, LCD_V_SYNC_IDX);
  ws_route(WS_DE, LCD_H_ENABLE_IDX);
  ws_route(WS_PCLK, LCD_PCLK_IDX);
  lcd_ll_set_clock_idle_level(lcd, false);
  lcd_ll_set_pixel_clock_edge(lcd, false);
  lcd_ll_enable_rgb_mode(lcd, true);
  lcd_ll_set_data_width(lcd, 16);
  lcd_ll_set_phase_cycles(lcd, 0, 0, 1);
  lcd_ll_enable_output_always_on(lcd, true);
  // HSYNC and VSYNC idle high (active-low pulses), DE idle low.
  lcd_ll_set_idle_level(lcd, true, true, false);
  lcd_ll_set_blank_cycles(lcd, 1, 1);
  lcd_ll_set_horizontal_timing(lcd, 8, 50, WS_SIZE, 10);
  lcd_ll_set_vertical_timing(lcd, 8, 20, WS_SIZE, 10);
  lcd_ll_enable_output_hsync_in_porch_region(lcd, true);
  lcd_ll_set_hsync_position(lcd, 0);
  lcd_ll_enable_auto_next_frame(lcd, true);
  esp_intr_alloc(ETS_LCD_CAM_INTR_SOURCE, ESP_INTR_FLAG_LEVEL1, ws_vsync_isr, NULL, NULL);
  lcd_ll_enable_interrupt(lcd, LCD_LL_EVENT_VSYNC_END, true);

  lcd_ll_stop(lcd);
  lcd_ll_fifo_reset(lcd);
  gdma_ll_tx_set_desc_addr(&GDMA, WS_DMA_CH, (uint32_t)(uintptr_t)&ws_nodes[0]);
  gdma_ll_tx_start(&GDMA, WS_DMA_CH);
  k_busy_wait(1);  // let the DMA fill the LCD FIFO before the engine starts
  lcd_ll_start(lcd);
}

// Two palette pixels per byte (low nibble first) to two RGB565 pixels.
static uint32_t ws_pairs[256];
static int ws_theme = -1;
// Write CPU changes back to PSRAM before the DMA reads them. The HAL's
// patched Cache_WriteBack_Addr needs an assembly helper that Zephyr's HAL
// build does not compile. Every flush here is whole rows of a 64-byte aligned
// buffer, so only the patch's aligned path applies: the ROM write-back with
// D-cache autoload suspended (esp_rom_cache_esp32s2_esp32s3.c).
_Static_assert(WS_ROW_BYTES % 64 == 0, "rows must be whole cache lines");
extern int rom_Cache_WriteBack_Addr(uint32_t addr, uint32_t size);
static void ws_flush(const void *start, size_t bytes) {
  uint32_t autoload = Cache_Suspend_DCache_Autoload();
  rom_Cache_WriteBack_Addr((uint32_t)(uintptr_t)start, bytes);
  Cache_Resume_DCache_Autoload(autoload);
}
static void ws_fill_rows(int first, int count, uint16_t color) {
  uint16_t *p = &ws_fb[first * WS_SIZE];
  for (int i = 0; i < count * WS_SIZE; i++) p[i] = color;
  ws_flush(p, count * WS_ROW_BYTES);
}
static uint16_t ws_bg(void) {
  unsigned slot = 0;
  while (slot < ARRAY_SIZE(palette) - 1 && palette[slot] != BG) slot++;
  return display_color(slot);
}
static void ws_palette(void) {
  if (ws_theme == prefs.theme) return;
  for (unsigned i = 0; i < 256; i++) {
    uint32_t first = display_color(i & 15), second = display_color(i >> 4);
    // Turned 180 degrees, the second pixel lands at the lower address.
    ws_pairs[i] = WS_ROTATE_180 ? (second | first << 16) : (first | second << 16);
  }
  ws_fill_rows(0, WS_TOP, ws_bg());
  ws_fill_rows(WS_TOP + 272, WS_SIZE - WS_TOP - 272, ws_bg());
  ws_theme = prefs.theme;
}
static void board_write(int x, int y, int w, int h) {
  ws_palette();
  for (int row = y; row < y + h; row++) {
    const uint8_t *src = pixels + row * 240 + x / 2;
#if WS_ROTATE_180
    uint32_t *dst = (uint32_t *)&ws_fb[(WS_SIZE - 1 - WS_TOP - row) * WS_SIZE + WS_SIZE - 2 - x];
    for (int j = 0; j < w / 2; j++) *dst-- = ws_pairs[src[j]];
#else
    uint32_t *dst = (uint32_t *)&ws_fb[(WS_TOP + row) * WS_SIZE + x];
    for (int j = 0; j < w / 2; j++) *dst++ = ws_pairs[src[j]];
#endif
  }
  int first = WS_ROTATE_180 ? WS_SIZE - WS_TOP - y - h : WS_TOP + y;
  ws_flush(&ws_fb[first * WS_SIZE], h * WS_ROW_BYTES);
  batch_bursts += w * h / 32;
}

static void board_lcd_init(void) {
  if (!ws_exio_init()) return;  // without the expander the panel stays in reset
  ws_exio_set(WS_EXIO_LCD_RST, false);
  k_msleep(10);
  ws_exio_set(WS_EXIO_LCD_RST, true);
  k_msleep(120);
  ws_panel_setup();
  ws_palette();
  ws_fill_rows(WS_TOP, 272, ws_bg());
  ws_rgb_start();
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

// GT911 reports 480x480 panel coordinates. Map each contact into the native
// 480x272 band and drop contacts on the bands above and below it.
static void ws_map_records(uint8_t *b, int points, int scale, uint8_t keep) {
  int kept = 0;
  for (int i = 0; i < points; i++) {
    uint8_t *r = b + 1 + 8 * i;
    if (!(keep & BIT(i))) continue;
    int x = r[1] | r[2] << 8, y = r[3] | r[4] << 8;
    if (WS_ROTATE_180) {
      x = (WS_SIZE * scale - 1) - x;
      y = (WS_SIZE * scale - 1) - y;
    }
    y -= WS_TOP * scale;
    r[1] = x; r[2] = x >> 8; r[3] = y; r[4] = y >> 8;
    memmove(b + 1 + 8 * kept++, r, 8);
  }
  b[0] = (b[0] & 0xf0) | kept;
}
static int board_touch_map(uint8_t *b, int points) {
  uint8_t keep = 0;
  for (int i = 0; i < points; i++) {
    const uint8_t *r = b + 1 + 8 * i;
    int y = r[3] | r[4] << 8;
    if (WS_ROTATE_180) y = WS_SIZE - 1 - y;
    if (y >= WS_TOP && y < WS_TOP + 272) keep |= BIT(i);
  }
  if (gt_factor == 4) ws_map_records(gt_raw, points, 4, keep);
  ws_map_records(b, points, 1, keep);
  return __builtin_popcount(keep);
}
