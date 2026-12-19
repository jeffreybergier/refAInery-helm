#include "viewport.h"

#include <assert.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>

int main(void)
{
  assert(rf_scroll_clamp(-1, 400, 50, 10000) == 0);
  assert(rf_scroll_clamp(INT_MAX, 400, 50, 10000) == 499600);
  assert(rf_scroll_clamp(1, 400, 50, 3) == 0);
  assert(rf_scroll_clamp(INT_MAX, 400, 50, SIZE_MAX) == INT_MAX);
  assert(rf_scroll_prepend(13, 50, 48) == 2413);
  assert(rf_scroll_prepend(13, 50, SIZE_MAX) == INT_MAX);
  assert(rf_scroll_prepend(-9, 50, 0) == 0);
  RFRange r = rf_visible(100003, 400, 50, 10000);
  assert(r.first == 1999 && r.end == 2010);
  r = rf_visible(0, 400, 50, 3);
  assert(r.first == 0 && r.end == 3);
  r = rf_visible(INT_MAX, 400, 50, 10000);
  assert(r.first == 9991 && r.end == 10000);
  r = rf_visible(INT_MAX, INT_MAX, 1, SIZE_MAX);
  assert(r.first == (size_t)INT_MAX - 1 && r.end == (size_t)INT_MAX * 2 + 1);
  r = rf_visible(0, 400, 0, 3);
  assert(!r.first && !r.end);
  puts("viewport: bounded visibility, overscan and clamp passed");
  return 0;
}
