#include "screen_rows.h"
#include <assert.h>
#include <string.h>

int main(void)
{
  RFEntry entries[3] = { { .id = "newest" }, { .id = "middle" }, { .id = "oldest" } };
  RFSend pending[1] = { { .text = "outgoing" } };
  RFFrozenRows frozen;
  RFRowSource live = { .kind = RF_ROWS_ENTRIES, .first = 97, .n = 3,
    .entries = entries, .pending = pending, .pending_n = 1 };
  RFRange span = rf_rows_span(live.kind, 100, (RFRange){ 0, 2 });
  assert(span.first == 98 && span.end == 100);
  RFRowSource copy = rf_rows_freeze(&frozen, live, span);
  assert(copy.first == 98 && copy.n == 2 && copy.pending_n == 1);
  assert(rf_rows_slot(copy, 99) == 1 && rf_rows_slot(copy, 97) == -1);
  strcpy(entries[2].id, "reused live cache");
  strcpy(pending[0].text, "different draft");
  assert(!strcmp(copy.entries[1].id, "oldest") && !strcmp(copy.pending[0].text, "outgoing"));

  span = rf_rows_span(RF_ROWS_ENTRIES, 100, (RFRange){ 99, 103 });
  assert(span.first == 0 && span.end == 1); /* Pending rows aren't SQLite offsets. */
  RFUnit unit = { .title = "FLOOR snapshot" };
  live = (RFRowSource){ .kind = RF_ROWS_SESSIONS, .first = 42, .n = 1, .units = &unit };
  copy = rf_rows_freeze(&frozen, live, (RFRange){ 42, 43 });
  unit.title[0] = '\0';
  assert(!strcmp(copy.units[rf_rows_slot(copy, 42)].title, "FLOOR snapshot"));
  return 0;
}
