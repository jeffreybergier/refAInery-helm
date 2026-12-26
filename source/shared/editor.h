#ifndef HELM_EDITOR_H
#define HELM_EDITOR_H

/* Byte offsets always point to UTF-8 boundaries. The composition string is
 * owned by SDL until commit and never becomes part of the selected range. */
typedef struct { size_t caret, anchor; } RFEdit;

static size_t edit_step(const char *s, size_t i, int right)
{
  if (right && s[i]) {
    do { ++i; } while (((unsigned char)s[i] & 0xc0) == 0x80);
  } else if (!right && i) {
    do { --i; } while (i && ((unsigned char)s[i] & 0xc0) == 0x80);
  }
  return i;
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

/* Keep the caret visible in the compact field, including after long pastes. */
static void edit_preview(const RFEdit *e, const char *text, int width, int multiline, char *out)
{
  size_t len = strlen(text), pos = e->caret > len ? len : e->caret, start = pos;
  int columns = width / 16 - 2;
  if (columns > 100) columns = 100;
  if (multiline) columns *= 3;
  int breaks = 0;
  for (int i = 0; i < columns * 2 / 3 && start; ++i) {
    size_t prev = edit_step(text, start, 0);
    if (multiline && text[prev] == '\n' && ++breaks > 2) break;
    start = prev;
  }
  for (int i = 0; i < columns && start <= len; ++i) {
    if (start == pos) *out++ = '|';
    else if (start == e->anchor) *out++ = ':';
    if (start == len) break;
    size_t next = edit_step(text, start, 1);
    if ((!multiline && text[start] == '\n') || text[start] == '\r' || text[start] == '\t') *out++ = ' ';
    else { memcpy(out, text + start, next - start); out += next - start; }
    start = next;
  }
  *out = 0;
}
#endif
