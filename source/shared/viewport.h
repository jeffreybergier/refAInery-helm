#ifndef RF_VIEWPORT_H
#define RF_VIEWPORT_H

#include <stddef.h>

typedef struct { size_t first, end; } RFRange;

/* Positive scroll is distance from the top. [first,end) includes overscan. */
int rf_scroll_clamp(int scroll, int height, int row_height, size_t count);
RFRange rf_visible(int scroll, int height, int row_height, size_t count);
/* Offset after prepending rows, preserving the reader's current anchor. */
int rf_scroll_prepend(int scroll, int row_height, size_t added);

#endif
