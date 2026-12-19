#include "viewport.h"

#include <limits.h>
#include <stdint.h>

int rf_scroll_clamp(int scroll, int height, int row_height, size_t count)
{
  if (scroll <= 0 || row_height <= 0 || height <= 0 || count == 0) return 0;
  uint64_t requested = (uint64_t)height + (uint64_t)scroll;
  if (count > requested / (uint64_t)row_height) return scroll;
  uint64_t total = (uint64_t)count * (uint64_t)row_height;
  return total <= (uint64_t)height ? 0 : (int)(total - (uint64_t)height);
}

RFRange rf_visible(int scroll, int height, int row_height, size_t count)
{
  RFRange range = { 0, 0 };
  if (height <= 0 || row_height <= 0 || count == 0) return range;
  uint64_t top = (uint64_t)rf_scroll_clamp(scroll, height, row_height, count);
  uint64_t bottom = top + (uint64_t)height;
  size_t first = (size_t)(top / (uint64_t)row_height);
  uint64_t end = (bottom + (uint64_t)row_height - 1) / (uint64_t)row_height + 1;
  range.first = first ? first - 1 : 0;
  range.end = end > count ? count : (size_t)end;
  return range;
}

int rf_scroll_prepend(int scroll, int row_height, size_t added)
{
  if (scroll < 0) scroll = 0;
  if (row_height <= 0) return scroll;
  if (added > (size_t)((INT_MAX - scroll) / row_height)) return INT_MAX;
  return scroll + (int)added * row_height;
}
