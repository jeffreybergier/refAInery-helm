#ifndef HELM_EDITOR_H
#define HELM_EDITOR_H

/* Byte offsets always point to UTF-8 boundaries. The composition string is
 * owned by SDL until commit and never becomes part of the selected range. */
typedef struct { size_t caret, anchor; } RFEdit;

/* Bounded slices also occur inside rich text. Keep kana marks, combining
 * accents, variation selectors, skin tones, flags and ZWJ sequences intact. */
static size_t edit_cluster(const char *s, size_t n)
{
  size_t i = 0;
  int join = 0, flag = 0;
  while (i < n && s[i]) {
    size_t j = i;
    unsigned c = (unsigned char)s[j++];
    if (c >= 192) {
      c &= c < 224 ? 31 : c < 240 ? 15 : 7;
      while (j < n && ((unsigned char)s[j] & 192) == 128)
        c = (c << 6) | (s[j++] & 63);
    }
    int regional = c >= 0x1f1e6 && c <= 0x1f1ff;
    int mark = (c >= 0x300 && c <= 0x36f) || c == 0x3099 || c == 0x309a ||
      (c >= 0xfe00 && c <= 0xfe0f) || (c >= 0x1f3fb && c <= 0x1f3ff) || c == 0x20e3;
    if (i && (c == '\n' || (!join && !mark && c != 0x200d && !(flag && regional)))) break;
    join = c == 0x200d;
    flag = !i && regional;
    i = j;
    if (c == '\n') break;
  }
  return i;
}

static size_t edit_step(const char *s, size_t i, int right)
{
  if (right) return i + edit_cluster(s + i, strlen(s + i));
  size_t prev = 0, next = 0;
  while (next < i) {
    prev = next;
    next += edit_cluster(s + prev, i - prev);
  }
  return prev;
}

static int edit_insert(RFEdit *e, char *text, const char *insert)
{
  size_t first = e->caret < e->anchor ? e->caret : e->anchor;
  size_t end = e->caret > e->anchor ? e->caret : e->anchor;
  size_t n = strlen(insert), len = strlen(text);
  if (end > len || n + len - (end - first) > TEXT_LIMIT) return 0;
  memmove(text + first + n, text + end, len - end + 1);
  memcpy(text + first, insert, n);
  e->anchor = e->caret = first + n;
  return 1;
}

static int edit_key(RFEdit *e, char *text, SDL_Keysym key)
{
  int shift = key.mod & KMOD_SHIFT, command = key.mod & (KMOD_CTRL | KMOD_GUI);
  size_t first = e->caret < e->anchor ? e->caret : e->anchor;
  size_t end = e->caret > e->anchor ? e->caret : e->anchor;
  if (end > strlen(text)) return 0;
  if (command && key.sym == SDLK_a) {
    e->anchor = 0;
    e->caret = strlen(text);
  } else if (command && (key.sym == SDLK_c || key.sym == SDLK_x)) {
    if (end > first) {
      char saved = text[end];
      text[end] = 0;
      int copied = SDL_SetClipboardText(text + first) == 0;
      text[end] = saved;
      if (copied && key.sym == SDLK_x) edit_insert(e, text, "");
    }
  } else if (command && key.sym == SDLK_v) {
    char *clip = SDL_GetClipboardText();
    if (clip && *clip) edit_insert(e, text, clip);
    SDL_free(clip);
  } else if (key.sym == SDLK_HOME || key.sym == SDLK_END ||
             key.sym == SDLK_LEFT || key.sym == SDLK_RIGHT) {
    int right = key.sym == SDLK_RIGHT;
    if (key.sym == SDLK_HOME) e->caret = 0;
    else if (key.sym == SDLK_END) e->caret = strlen(text);
    else if (!shift && first < end) e->caret = right ? end : first;
    else e->caret = edit_step(text, e->caret, right);
    if (!shift) e->anchor = e->caret;
  } else if (key.sym == SDLK_BACKSPACE || key.sym == SDLK_DELETE) {
    if (first == end) e->anchor = edit_step(text, e->caret, key.sym == SDLK_DELETE);
    edit_insert(e, text, "");
  } else if (shift && key.sym == SDLK_RETURN) edit_insert(e, text, "\n");
  else return 0;
  return 1;
}

static int edit_width(unsigned char c)
{
  return c >= 128 || strchr("WM@%", c) ? 16 : strchr(" .,:;il!", c) ? 5 : 9;
}

/* Painting and hit testing share the same three-line window. */
static size_t edit_line(const char *s, size_t n, size_t i, int width)
{
  int x = 0;
  while (i < n && s[i] != '\n') {
    x += edit_width((unsigned char)s[i]);
    if (x > width - 34) break;
    i += edit_cluster(s + i, n - i);
  }
  return i;
}

static size_t edit_top(const RFEdit *e, const char *s, size_t n, int width)
{
  size_t a = 0, b = 0, i = 0;
  while (i < n) {
    size_t end = edit_line(s, n, i, width);
    if (end == n || end < i || (end == i && s[i] != '\n')) break;
    size_t next = end + (s[end] == '\n');
    if (next > e->caret) break;
    a = b; b = i; i = next;
  }
  return a;
}

static size_t edit_hit(const RFEdit *e, const char *s, int width, int x, int y)
{
  size_t n = strlen(s), i = edit_top(e, s, n, width);
  for (int row = 0; row < 3; ++row) {
    size_t end = edit_line(s, n, i, width);
    if (y < 20 || row == 2 || end == n) {
      while (i < end) {
        int w = edit_width((unsigned char)s[i]);
        if (x < w / 2) break;
        x -= w;
        i += edit_cluster(s + i, end - i);
      }
      return i;
    }
    i = end + (s[end] == '\n');
    y -= 20;
  }
  return i;
}

/* Return the byte offset before preedit text, not the first literal '|'. */
static size_t edit_preview(const RFEdit *e, const char *text, int width, const char *ime, char *out)
{
  char *start = out;
  size_t caret = 0;
  size_t n = strlen(text), i = edit_top(e, text, n, width);
  char *limit = out + RF_TEXT_SIZE - 1;
  for (int row = 0; row < 3; ++row) {
    size_t end = edit_line(text, n, i, width);
    while (i <= end) {
      if (i == end && end < n && text[i] != '\n') break;
      if (i == e->caret && limit - out > (ptrdiff_t)strlen(ime)) {
        caret = (size_t)(out - start);
        memcpy(out, ime, strlen(ime)); out += strlen(ime); *out++ = '|';
      } else if (i == e->anchor && out < limit) *out++ = ':';
      if (i == end) break;
      size_t bytes = edit_cluster(text + i, end - i);
      if (bytes > (size_t)(limit - out)) { *out = 0; return caret; }
      memcpy(out, text + i, bytes); out += bytes; i += bytes;
    }
    if (end == n || row == 2 || out == limit) break;
    *out++ = '\n';
    i = end + (text[end] == '\n');
  }
  *out = 0;
  return caret;
}
#endif
