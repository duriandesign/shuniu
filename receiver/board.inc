// Board I/O interface, included once by flush.inc inside panel.c's single
// translation unit. Keep implementations static so the compiler can inline
// them exactly as before; the UI never touches pins, buses or panel commands.
//
// Each board file provides:
//   void board_lcd_init(void)
//     Reset and configure the panel. Called once before the first present().
//   void board_write(int x, int y, int w, int h)
//     Send one dirty window from `pixels` (4-bit palette indices, native
//     480x272 layout) to the panel. Windows start and end on pixel pairs.
//     Add each replayed window to lcd_replays and transfer units to batch_bursts.
//   void board_touch_reset(void)
//     Reset the GT911 so that it answers at I2C address 0x5d on `bus`.
//   void board_backlight(int pct)
//     Apply 0..100 percent brightness. panel.c skips repeated values.
//
// Available here: pixels, cache, display_color(), prefs, the transfer
// counters from flush.inc, and the Zephyr headers included by panel.c.
// Native geometry is still 480x272 throughout the shared code.
#include "board_jc4827w543.inc"
