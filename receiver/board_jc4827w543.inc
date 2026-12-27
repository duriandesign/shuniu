// Guition JC4827W543: low-rate, write-only NV3041A QSPI and GT911 touch.
// Implements the interface described in board.inc.
#include <soc/gpio_reg.h>
#include <zephyr/drivers/pwm.h>
static const struct device *bank(int n) {
  return n < 32 ? DEVICE_DT_GET(DT_NODELABEL(gpio0))
                : DEVICE_DT_GET(DT_NODELABEL(gpio1));
}
static void output(int n, bool high) {
  gpio_pin_configure(bank(n), n % 32,
                     high ? GPIO_OUTPUT_HIGH : GPIO_OUTPUT_LOW);
}
#define CS BIT(13)
#define CLK BIT(15)
#define D0 BIT(21)
#define QUAD (BIT(16) | BIT(8) | BIT(7))
static inline void pulse(void) {
  sys_write32(CLK, GPIO_OUT1_W1TS_REG);
  sys_write32(CLK, GPIO_OUT1_W1TC_REG);
}
static void serial(uint8_t v) {
  for (int i = 7; i >= 0; i--) {
    sys_write32(D0, (v & BIT(i)) ? GPIO_OUT_W1TS_REG : GPIO_OUT_W1TC_REG);
    pulse();
  }
}
static void begin(uint8_t prefix, uint8_t reg) {
  sys_write32(CS, GPIO_OUT1_W1TC_REG);
  serial(prefix);
  serial(0);
  serial(reg);
  serial(0);
}
static void end(void) { sys_write32(CS, GPIO_OUT1_W1TS_REG); }
static void cmd(uint8_t r) {
  begin(2, r);
  end();
}
static void range(uint8_t r, int start, int len) {
  int last = start + len - 1;
  begin(2, r);
  serial(start >> 8);
  serial(start);
  serial(last >> 8);
  serial(last);
  end();
}
#include "qspi.inc"
struct quad_step {
  uint32_t data, d0_reg;
};
static inline __attribute__((always_inline)) void send_color(const struct quad_step *steps) {
  // NV3041A samples on rising CLK. Drop CLK and clear D1..3 together,
  // then establish all four data lines before the next rising edge.
#pragma GCC unroll 4
  for (int i = 0; i < 4; i++) {
    sys_write32(CLK | QUAD, GPIO_OUT1_W1TC_REG);
    sys_write32(steps[i].data, GPIO_OUT1_W1TS_REG);
    sys_write32(D0, steps[i].d0_reg);
    sys_write32(CLK, GPIO_OUT1_W1TS_REG);
  }
}
static void board_write(int x, int y, int w, int h) {
  static struct quad_step colors[16][4];
  static int active = -1;
  if (active != prefs.theme) {
    for (int c = 0; c < 16; c++)
      for (int i = 0; i < 4; i++) {
        unsigned v = display_color(c) >> (12 - 4 * i);
        colors[c][i].data = ((v & 2) << 15) | ((v & 4) << 6) | ((v & 8) << 4);
        colors[c][i].d0_reg = (v & 1) ? GPIO_OUT_W1TS_REG : GPIO_OUT_W1TC_REG;
      }
    fifo_palette();
    if (active < 0) fifo_init();
    active = prefs.theme;
  }
  int top = y, bottom = y + h;
window:
  range(0x2a, x, w);
  range(0x2b, top, bottom - top);
  cmd(0x2c);
  begin(0x32, 0x3c);
  if (fifo_ready) {
    fifo_route(true);
    fifo_ready = fifo_pixels(x, y, w, h);
    end();
    fifo_route(false);
    if (!fifo_ready) {
      atomic_inc(&lcd_replays);
      goto window;
    }
    batch_bursts += w * h / 32;
    return;
  }
  for (int row = top; row < bottom; row++) {
    // Tile windows always begin and end on whole packed pixel pairs.
    const uint8_t *src = pixels + row * 240 + x / 2;
    for (int j = 0; j < w / 2; j++) {
      unsigned pair = src[j];
      send_color(colors[pair & 15]);
      send_color(colors[pair >> 4]);
    }
  }
  sys_write32(CLK, GPIO_OUT1_W1TC_REG);
  end();
}
static void board_lcd_init(void) {

  output(45, true);
  output(47, false);
  output(21, false);
  output(48, false);
  output(40, false);
  output(39, false);
  static const uint8_t regs[][2] = {
#include "panel_regs.inc"
  };
  for (int i = 0; i < ARRAY_SIZE(regs); i++) {
    begin(2, regs[i][0]);
    serial(regs[i][1]);
    end();
  }
  cmd(0x11);
  k_msleep(120);
  cmd(0x21);
  cmd(0x29);
  k_msleep(50);
}
// RST on GPIO38, INT on GPIO3. INT low through reset selects address 0x5d.
static void board_touch_reset(void) {
  output(38, false);
  output(3, false);
  k_msleep(15);
  gpio_pin_set(bank(38), 6, 1);
  k_msleep(60);
  gpio_pin_configure(bank(3), 3, GPIO_INPUT);
  k_msleep(60);
}
// Touch already reports native panel coordinates.
static inline int board_touch_map(uint8_t *b, int points) {
  ARG_UNUSED(b);
  return points;
}
static void board_backlight(int pct) {
  const struct device *dev = DEVICE_DT_GET(DT_NODELABEL(ledc0));
  if (!device_is_ready(dev) ||
      pwm_set(dev, 0, PWM_USEC(500), PWM_USEC(5) * pct, 0)) {
    output(1, pct > 0);
  }
}
