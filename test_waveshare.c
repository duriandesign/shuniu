// SPDX-License-Identifier: MIT
// Waveshare ESP32-S3-Touch-LCD-4 board file on the host: pixel placement in
// the PSRAM frame, cache write-back coverage, the DMA ring, expander control
// and touch mapping. LCD_CAM, GDMA and GPIO are stubbed; no timing is tested.
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define SHUNIU_HOST_TEST 1
#define BIT(n) (1u << (n))
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define ARG_UNUSED(x) (void)(x)
#define __aligned(n) __attribute__((aligned(n)))
struct device { int id; };
static const struct device gpio0, gpio1, i2c0;
#define DEVICE_DT_GET(x) (&x)
#define DT_NODELABEL(x) x
#define GPIO_OUTPUT_HIGH 1
#define GPIO_OUTPUT_LOW 2
#define GPIO_INPUT 3
static int pin_mode[49];
static int gpio_pin_configure(const struct device *d, int pin, int flags) {
  pin_mode[pin + (d == &gpio1 ? 32 : 0)] = flags;
  return 0;
}
static int gpio_pin_set(const struct device *d, int pin, int value) {
  (void)d; (void)pin; (void)value;
  return 0;
}
static const struct device *const bus = &i2c0;
static bool device_is_ready(const struct device *d) { return d == &i2c0; }
// TCA9554: output (1) and configuration (3) registers, with a write log.
static uint8_t exio_out = 0xff, exio_cfg = 0xff, exio_log[64];
static int exio_writes;
static int i2c_write(const struct device *d, const uint8_t *msg, int n, int addr) {
  assert(d == &i2c0 && addr == 0x20 && n == 2);
  if (msg[0] == 1) {
    exio_out = msg[1];
    if (exio_writes < (int)sizeof exio_log) exio_log[exio_writes++] = msg[1];
  } else {
    assert(msg[0] == 3);
    exio_cfg = msg[1];
  }
  return 0;
}
static void k_msleep(int ms) { assert(ms > 0); }
static void k_busy_wait(int us) { assert(us > 0); }
// LCD_CAM and GDMA: accept the calls, keep nothing.
typedef struct { int unused; } lcd_cam_dev_t;
typedef struct { int unused; } gdma_dev_t;
static lcd_cam_dev_t LCD_CAM;
static gdma_dev_t GDMA;
typedef struct dma_descriptor_s {
  struct {
    uint32_t size : 12, length : 12, reserved : 4, err_eof : 1, reserved29 : 1, suc_eof : 1, owner : 1;
  } dw0;
  void *buffer;
  struct dma_descriptor_s *next;
} dma_descriptor_t;
#define DMA_DESCRIPTOR_BUFFER_OWNER_DMA 1
#define LCD_LL_FIFO_DEPTH 16
#define LCD_LL_EVENT_VSYNC_END 1
#define LCD_CLK_SRC_PLL160M 3
#define GDMA_TRIG_PERIPH_LCD 0
#define SOC_GDMA_TRIG_PERIPH_LCD0 5
#define GDMA_LL_EXT_MEM_BK_SIZE_64B 2
#define LCD_DATA_OUT0_IDX 133
#define LCD_H_ENABLE_IDX 150
#define LCD_H_SYNC_IDX 151
#define LCD_V_SYNC_IDX 152
#define LCD_PCLK_IDX 154
#define PERIPH_GDMA_MODULE 1
#define PERIPH_LCD_CAM_MODULE 2
#define ETS_LCD_CAM_INTR_SOURCE 24
#define ESP_INTR_FLAG_LEVEL1 2
static void lcd_stub(lcd_cam_dev_t *dev, ...) { assert(dev == &LCD_CAM); }
static void gdma_stub(gdma_dev_t *dev, ...) { assert(dev == &GDMA); }
static uint32_t lcd_ll_get_interrupt_status(lcd_cam_dev_t *dev) { lcd_stub(dev); return 0; }
#define lcd_ll_clear_interrupt_status lcd_stub
#define lcd_ll_enable_clock lcd_stub
#define lcd_ll_select_clk_src lcd_stub
#define lcd_ll_set_group_clock_coeff lcd_stub
#define lcd_ll_set_pixel_clock_prescale lcd_stub
#define lcd_ll_fifo_reset lcd_stub
#define lcd_ll_reset lcd_stub
#define lcd_ll_enable_interrupt lcd_stub
#define lcd_ll_set_clock_idle_level lcd_stub
#define lcd_ll_set_pixel_clock_edge lcd_stub
#define lcd_ll_enable_rgb_mode lcd_stub
#define lcd_ll_set_data_width lcd_stub
#define lcd_ll_set_phase_cycles lcd_stub
#define lcd_ll_enable_output_always_on lcd_stub
#define lcd_ll_set_idle_level lcd_stub
#define lcd_ll_set_blank_cycles lcd_stub
#define lcd_ll_set_horizontal_timing lcd_stub
#define lcd_ll_set_vertical_timing lcd_stub
#define lcd_ll_enable_output_hsync_in_porch_region lcd_stub
#define lcd_ll_set_hsync_position lcd_stub
#define lcd_ll_enable_auto_next_frame lcd_stub
#define lcd_ll_stop lcd_stub
#define lcd_ll_start lcd_stub
#define gdma_ll_enable_clock gdma_stub
#define gdma_ll_tx_reset_channel gdma_stub
#define gdma_ll_tx_connect_to_periph gdma_stub
#define gdma_ll_tx_enable_owner_check gdma_stub
#define gdma_ll_tx_enable_auto_write_back gdma_stub
#define gdma_ll_tx_enable_data_burst gdma_stub
#define gdma_ll_tx_enable_descriptor_burst gdma_stub
#define gdma_ll_tx_set_block_size_psram gdma_stub
#define gdma_ll_tx_set_desc_addr gdma_stub
#define gdma_ll_tx_start gdma_stub
static void periph_module_enable(int module) { assert(module == 1 || module == 2); }
static int routed[49];
static void esp_rom_gpio_connect_out_signal(int pin, int signal, bool inv, bool oen_inv) {
  assert(pin >= 0 && pin < 49 && !inv && !oen_inv);
  routed[pin] = signal;
}
static void (*vsync_isr)(void *);
static int esp_intr_alloc(int source, int flags, void (*handler)(void *), void *arg, void *ret) {
  assert(source == 24 && flags == 2 && !arg && !ret);
  vsync_isr = handler;
  return 0;
}
// Cache write-back: the board passes a 32-bit address; recover the offset.
// The ROM call is only safe for whole cache lines with autoload suspended.
static uint8_t flushed[480 * 480 * 2];
static uint32_t fb_base32;
static int autoload_suspended;
static uint32_t Cache_Suspend_DCache_Autoload(void) {
  assert(!autoload_suspended);
  autoload_suspended = 1;
  return 0x5a;
}
static void Cache_Resume_DCache_Autoload(uint32_t autoload) {
  assert(autoload_suspended && autoload == 0x5a);
  autoload_suspended = 0;
}
int rom_Cache_WriteBack_Addr(uint32_t addr, uint32_t size) {
  uint32_t offset = addr - fb_base32;
  assert(autoload_suspended && offset % 64 == 0 && size % 64 == 0);
  assert(offset + size <= sizeof flushed);
  memset(flushed + offset, 1, size);
  return 0;
}
// Shared state normally provided by canvas.inc and panel.c.
#define BG 0x18e5
static const uint16_t palette[16] = {0x18e5, 0x1111, 0x2222, 0x3333, 0x4444, 0x5555, 0x6666, 0x7777,
                                     0x0000, 0xffff, 0xad55, 0xc488, 0xfdfd, 0xd42b, 0xf249, 0xfe29};
static struct { int theme; } prefs;
static uint16_t display_color(unsigned slot) { return palette[slot] ^ (prefs.theme ? 0x0101 : 0); }
static uint8_t pixels[480 * 272 / 2];
static unsigned batch_bursts;
#include "receiver/board_waveshare_lcd4.inc"
static unsigned gt_factor = 1;
static uint8_t gt_raw[41];

static int pixel(int x, int y) {
  uint8_t pair = pixels[y * 240 + x / 2];
  return x & 1 ? pair >> 4 : pair & 15;
}
static int panel_index(int x, int y) {
  int col = x, row = WS_TOP + y;
  if (WS_ROTATE_180) { col = WS_SIZE - 1 - col; row = WS_SIZE - 1 - row; }
  return row * WS_SIZE + col;
}
static void check_frame(void) {
  for (int y = 0; y < 272; y++)
    for (int x = 0; x < 480; x++) assert(ws_fb[panel_index(x, y)] == display_color(pixel(x, y)));
  for (int row = 0; row < WS_SIZE; row++)
    if (row < WS_TOP || row >= WS_TOP + 272)
      for (int col = 0; col < WS_SIZE; col++) assert(ws_fb[row * WS_SIZE + col] == ws_bg());
}
static void write_window(int x, int y, int w, int h) {
  memset(flushed, 0, sizeof flushed);
  board_write(x, y, w, h);
  for (int yy = y; yy < y + h; yy++)
    for (int xx = x; xx < x + w; xx++) {
      int i = panel_index(xx, yy) * 2;
      assert(flushed[i] && flushed[i + 1]);
    }
}
static void set_contact(uint8_t *b, int i, int id, int x, int y) {
  uint8_t *r = b + 1 + 8 * i;
  r[0] = id; r[1] = x; r[2] = x >> 8; r[3] = y; r[4] = y >> 8; r[5] = 10 + i; r[6] = 0; r[7] = 0;
}
static void contact(const uint8_t *b, int i, int *id, int *x, int *y) {
  const uint8_t *r = b + 1 + 8 * i;
  *id = r[0]; *x = r[1] | r[2] << 8; *y = r[3] | r[4] << 8;
}
// Panel y for a native band row, before the 180-degree turn is undone.
static int panel_y(int row) { return WS_ROTATE_180 ? WS_SIZE - 1 - row : row; }
static int panel_x(int col) { return WS_ROTATE_180 ? WS_SIZE - 1 - col : col; }

int main(void) {
  fb_base32 = (uint32_t)(uintptr_t)ws_fb;
  srand(1);

  // Start-up: latch before direction, LCD reset pulse, then panel and DMA.
  board_lcd_init();
  assert(exio_log[0] == BIT(3) && exio_cfg == 0xd0);
  assert(exio_writes >= 3 && !(exio_log[1] & BIT(2)) && (exio_log[2] & BIT(2)));
  assert(!(exio_out & BIT(1)) && (exio_out & BIT(3)) && vsync_isr);
  for (int i = 0; i < 16; i++) assert(routed[ws_data_pins[i]] == LCD_DATA_OUT0_IDX + i);
  assert(routed[38] == LCD_H_SYNC_IDX && routed[39] == LCD_V_SYNC_IDX);
  assert(routed[40] == LCD_H_ENABLE_IDX && routed[41] == LCD_PCLK_IDX);
  assert(!routed[19] && !routed[20]);  // native USB pins stay untouched
  vsync_isr(NULL);

  // The DMA ring covers the frame exactly, in 64-byte multiples.
  size_t total = 0;
  for (int i = 0; i < WS_NODES; i++) {
    assert(ws_nodes[i].buffer == (uint8_t *)ws_fb + total && ws_nodes[i].dw0.length % 64 == 0);
    assert(ws_nodes[i].dw0.owner == DMA_DESCRIPTOR_BUFFER_OWNER_DMA);
    assert(ws_nodes[i].next == &ws_nodes[(i + 1) % WS_NODES]);
    total += ws_nodes[i].dw0.length;
  }
  assert(total == sizeof ws_fb);
  assert(ws_restart.buffer == (uint8_t *)ws_fb + 34 && ws_restart.dw0.length == WS_CHUNK - 34);
  assert(ws_restart.next == &ws_nodes[1]);

  // Backlight and touch reset through the expander.
  board_backlight(50);
  assert(exio_out & BIT(1));
  board_backlight(0);
  assert(!(exio_out & BIT(1)));
  int before = exio_writes;
  board_touch_reset();
  assert(!(exio_log[before] & BIT(0)) && (exio_log[before + 1] & BIT(0)));
  assert(pin_mode[16] == GPIO_INPUT);

  // Full and partial redraws land in the right place and are written back.
  for (size_t i = 0; i < sizeof pixels; i++) pixels[i] = rand();
  write_window(0, 0, 480, 272);
  check_frame();
  for (int n = 0; n < 2000; n++) {
    int w = 2 * (1 + rand() % 240), h = 1 + rand() % 272;
    int x = 2 * (rand() % ((480 - w) / 2 + 1)), y = rand() % (272 - h + 1);
    for (int yy = y; yy < y + h; yy++)
      for (int xx = x; xx < x + w; xx += 2) pixels[yy * 240 + xx / 2] = rand();
    write_window(x, y, w, h);
  }
  check_frame();
  prefs.theme = 1;  // a theme change repaints the bands with the new colour
  write_window(0, 0, 480, 272);
  check_frame();

  // Touch: drop the contact on the top band, map the others, keep order.
  uint8_t b[1 + 8 * 5] = {0x80 | 3};
  set_contact(b, 0, 1, panel_x(100), panel_y(WS_TOP + 10));
  set_contact(b, 1, 2, panel_x(200), panel_y(50));
  set_contact(b, 2, 3, panel_x(300), panel_y(WS_TOP + 271));
  assert(board_touch_map(b, 3) == 2 && b[0] == (0x80 | 2));
  int id, x, y;
  contact(b, 0, &id, &x, &y);
  assert(id == 1 && x == 100 && y == 10);
  contact(b, 1, &id, &x, &y);
  assert(id == 3 && x == 300 && y == 271 && b[1 + 8 + 5] == 12);
  // Bottom band edge and beyond.
  set_contact(b, 0, 4, panel_x(0), panel_y(WS_TOP + 272));
  set_contact(b, 1, 5, panel_x(479), panel_y(WS_TOP));
  b[0] = 0x80 | 2;
  assert(board_touch_map(b, 2) == 1);
  contact(b, 0, &id, &x, &y);
  assert(id == 5 && x == 479 && y == 0);

  // Precision mode: gt_raw holds 4x coordinates and follows the same choice.
  gt_factor = 4;
  b[0] = gt_raw[0] = 0x80 | 2;
  set_contact(b, 0, 6, panel_x(240), panel_y(30));
  set_contact(b, 1, 7, panel_x(240), panel_y(WS_TOP + 100));
  set_contact(gt_raw, 0, 6, 4 * panel_x(240) + 1, 4 * panel_y(30) + 2);
  set_contact(gt_raw, 1, 7, 4 * panel_x(240) + 1, 4 * panel_y(WS_TOP + 100) + 2);
  assert(board_touch_map(b, 2) == 1 && gt_raw[0] == (0x80 | 1));
  contact(gt_raw, 0, &id, &x, &y);
  int ex = WS_ROTATE_180 ? 4 * 240 + 2 : 4 * 240 + 1, ey = WS_ROTATE_180 ? 4 * 100 + 1 : 4 * 100 + 2;
  assert(id == 7 && x == ex && y == ey);

  printf("waveshare: %u bursts, rotate180=%d\n", batch_bursts, WS_ROTATE_180);
  return 0;
}
