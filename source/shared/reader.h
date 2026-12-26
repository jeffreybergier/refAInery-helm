#ifndef HELM_READER_H
#define HELM_READER_H

/* One explicit reader snapshot, independent of the rolling preview window.
 * Keep previous page boundaries, not copies of paragraphs or textures. */
typedef struct {
  char *text;
  size_t *starts, page, capacity;
  char quote[RF_ID_SIZE];
} RFReader;

static void reader_close(RFReader *r)
{
  sqlite3_free(r->text);
  free(r->starts);
  *r = (RFReader){0};
}

/* Emit the same UTF-8 ranges for painting and pagination. Budget one em per
 * character, break at spaces where possible and keep explicit blank lines. */
static size_t reader_page(const RFReader *r, int width, int height, RFUIContext *ui)
{
  size_t offset = r->page ? r->starts[r->page - 1] : 0;
  const char *s = r->text;
  int columns = (width - 48) / 16;
  if (columns < 1) columns = 1;
  if (columns > 120) columns = 120;
  for (int y = 30; s[offset] && y < height - 78; y += 23) {
    char line[RF_TEXT_SIZE];
    size_t start = offset, space = start;
    for (int i = 0; i < columns && s[offset] && s[offset] != '\n'; ++i) {
      if (s[offset] == ' ') space = offset + 1;
      size_t bytes = text_cluster(s + offset, sizeof line);
      if (offset - start + bytes >= sizeof line) {
        if (offset > start) break;
        /* Even an unusually long chain must advance at a UTF-8 boundary. */
        bytes = sizeof line - 1;
        while (bytes && ((unsigned char)s[offset + bytes] & 192) == 128) --bytes;
        if (!bytes) bytes = 1;
      }
      offset += bytes;
    }
    if (s[offset] && s[offset] != '\n' && space > start + (offset - start) / 2)
      offset = space;
    if (ui) {
      size_t n = offset - start;
      if (n >= sizeof line) n = sizeof line - 1;
      memcpy(line, s + start, n);
      line[n] = 0;
      for (size_t i = 0; i < n; ++i) if (line[i] == '\t' || line[i] == '\r') line[i] = ' ';
      rf_label(ui, line, 24, y, width - 48, 1, RF_BODY);
    }
    if (s[offset] == '\n') ++offset;
  }
  return offset;
}

static int reader_next(RFReader *r, int width, int height)
{
  size_t next = reader_page(r, width, height, NULL);
  if (!r->text[next] || next <= (r->page ? r->starts[r->page - 1] : 0)) return 0;
  if (r->page == r->capacity) {
    size_t cap = r->capacity ? r->capacity * 2 : 16;
    size_t *starts = realloc(r->starts, cap * sizeof *starts);
    if (!starts) return 0;
    r->starts = starts;
    r->capacity = cap;
  }
  r->starts[r->page++] = next;
  return 1;
}
#endif
