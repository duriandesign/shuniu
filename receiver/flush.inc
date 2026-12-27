#include "dirty.h"
#include "mirror.inc"
atomic_t transfer_px, transfer_us, transfer_count;
atomic_t lcd_peak_us, lcd_bursts, lcd_replays, lcd_skips, touch_polls;
static unsigned batch_bursts;
#include "board.inc"
static unsigned skipped_batches;
static void present(void) {
  if (!cache.pending)
    return;
  uint32_t start = k_cycle_get_32();
  batch_bursts = 0;
  unsigned n = present_tiles(&cache, pixels, board_write);
  if (!n) { atomic_set(&lcd_skips, ++skipped_batches); return; }
  uint32_t elapsed = k_cyc_to_us_floor32(k_cycle_get_32() - start);
  if (elapsed > (uint32_t)atomic_get(&lcd_peak_us)) atomic_set(&lcd_peak_us, elapsed);
  atomic_add(&lcd_bursts, batch_bursts);
  atomic_set(&transfer_us, elapsed);
  atomic_set(&transfer_px, n);
  atomic_inc(&transfer_count);
}
