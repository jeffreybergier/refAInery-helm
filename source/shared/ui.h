#ifndef RF_UI_H
#define RF_UI_H

#define RF_CELL_HEIGHT 60
#include "theme.h"

#ifndef RF_TEXT_BYTES
#define RF_TEXT_BYTES (4u * 1024 * 1024)
#endif
#define RF_INK_SLOTS 256

typedef struct {
  SDL_Texture *texture;
  unsigned used;
  size_t bytes;
  int size, width, lines, bold, alignment;
  SDL_Point anchor;
  float scale;
  SDL_Color ink;
  char text[3073];
} RFInk;

typedef enum {
  RF_ICON_ROBOT, RF_ICON_SUN, RF_ICON_MOON, RF_ICON_CLOSE, RF_ICON_NEXT, RF_ICON_BACK,
  RF_ICON_DISC, RF_ICON_HALO, RF_ICON_DOT,
  RF_ICON_INBOX, RF_ICON_DRAFTS, RF_ICON_SENT, RF_ICON_ARCHIVE,
  RF_ICON_JUNK, RF_ICON_TRASH, RF_ICON_FOLDER, RF_ICON_REPLY, RF_ICON_FORWARD,
  RF_ICON_OPEN_MAIL, RF_ICON_CLOSED_MAIL, RF_ICON_SYNC, RF_ICON_WARNING, RF_ICON_STOP,
  RF_ICON_NEWS, RF_ICON_CLOCK, RF_ICON_CHAT, RF_ICON_DOWN, RF_ICON_CHECK, RF_ICON_VIDEO_SLASH,
  RF_ICON_HEADPHONES, RF_ICON_BACKWARD_FAST, RF_ICON_FORWARD_FAST, RF_ICON_PLAY,
  RF_ICON_PAUSE, RF_ICON_ROTATE_LEFT, RF_ICON_ROTATE_RIGHT, RF_ICON_SCALE_FILL, RF_ICON_SCALE_FIT,
  RF_ICON_CLOUD_ARROW_DOWN, RF_ICON_NORTH_EAST, RF_ICON_CARET, RF_ICON_BOX, RF_ICON_BOX_CHECKED,
  RF_ICON_TASK, RF_ICON_TASK_DONE, RF_ICON_GEAR, RF_ICON_DOWNLOAD, RF_ICON_PODCAST, RF_ICON_RSS,
  RF_ICON_LIST, RF_ICON_IMAGE, RF_ICON_PREVIOUS, RF_ICON_INLINE_NEXT, RF_ICON_RECURRING,
  RF_ICON_YOUTUBE, RF_ICON_DRIVE, RF_ICON_STEP, RF_ICON_LIKE, RF_ICON_LINE, RF_ICON_HOURGLASS,
  RF_ICON_STAMPS, RF_ICON_SEND, RF_ICON_ATOM, RF_ICON_TERMINAL,
  RF_ICON_PLUS, RF_ICON_SEARCH, RF_ICON_COUNT
} RFIcon;

/* Zero-initialize once per renderer. Purge before destroying the renderer. */
typedef struct {
  SDL_Renderer *renderer;
  const RFTheme *theme;
  RFInk cache[RF_INK_SLOTS];
  SDL_Texture *icons[RF_ICON_COUNT], *empty_icons[RF_ICON_COUNT], *progress_circle;
  SDL_Texture *circles[65]; /* Exact logical diameter, shared with rounded corners. */
  SDL_Texture *donut;
  double donut_ends[4];
  SDL_Color donut_colors[5];
  size_t ink_bytes;
  float scale;
  unsigned frame, misses;
  int bake_budget, next_frame;
  Uint8 texture_fade; /* 0: normal, 255: invisible. Never part of a cache key. */
} RFUIContext;

void rf_ui_begin(RFUIContext *ui, SDL_Renderer *renderer, const RFTheme *theme,
                 unsigned frame, int budget);
void rf_ui_purge(RFUIContext *ui);
/* Clockwise from twelve o'clock. A negative fraction spins with the supplied clock. */
void rf_progress_circle(RFUIContext *,int x,int y,int radius,double progress,Uint32 now);
int rf_icon_size(RFIcon icon);
void rf_icon(RFUIContext *ui, RFIcon icon, int x, int y, SDL_Color ink);
void rf_circle(RFUIContext *ui,int x,int y,int diameter,SDL_Color color);
void rf_round_fill(RFUIContext *ui,SDL_Rect box,SDL_Color color,int radius,int square_bottom);
void rf_token_ring(RFUIContext *ui,int x,int y,const double ends[4],const SDL_Color colors[5]);
void rf_text_icon(RFUIContext *ui,const char *label,int x,int y,int width,int size,int bold,SDL_Color ink,RFIcon icon);
typedef enum {
  RF_LARGE_TITLE, RF_NAV_TITLE, RF_PANEL_TITLE, RF_CARD_SMALL, RF_ROW_TITLE, RF_HEADLINE,
  RF_DETAIL_TITLE, RF_BODY, RF_BODY_MUTED, RF_NOTE, RF_NOTE_MUTED, RF_DETAIL,
  RF_CAPTION, RF_CAPTION_ALERT, RF_FOOTNOTE, RF_FOOTER,
  RF_ACCENT, RF_SIGNAL
} RFTextStyle;
void rf_wordmark(RFUIContext *ui, int x, int y);
void rf_label(RFUIContext *ui, const char *text, int x, int y, int width,
              int lines, RFTextStyle style);

typedef enum {
  RF_BUTTON, RF_COMPACT, RF_NAVIGATION, RF_FIELD, RF_SEARCH, RF_SELECTOR, RF_CHECKBOX, RF_CUSTOM,
  RF_TAB, RF_TIER, RF_ROUND, RF_PRIMARY_ROUND, RF_ICON_LABEL, RF_PLAIN, RF_PLAIN_ICON, RF_STATUS
} RFStyle;
typedef struct {
  int id;
  SDL_Rect frame;
  const char *title;
  RFStyle style;
  int selected, disabled, placeholder;
  /* Optional painted label with a trailing icon; title stays semantic. */
  const char *icon_label;
  RFIcon trailing_icon;
  RFIcon icon;
  int size; /* Zero uses the style's standard point size. */
  SDL_Color tint; /* Optional semantic ink for compact status buttons. */
} RFControl;

/* Replay the same pane-local declarations for paint, hit or feedback lookup.
 * No retained strings or stale hit regions between events. Last hit wins. */
typedef struct {
  RFUIContext *paint;
  int dx, pressed, hover;
  int x, y, find_id;
  int result;
  SDL_Rect frame;
} RFControls;

SDL_Color rf_mix(SDL_Color a,SDL_Color b,double t);
void rf_toast(RFUIContext *ui,SDL_Rect frame,const char *text);
void rf_center_label(RFUIContext *ui,SDL_Rect frame,const char *title,int size,SDL_Color ink);
void rf_empty_state(RFUIContext *ui,SDL_Rect frame,RFIcon icon,const char *message);
/* Returns the painted advance so adjacent text can use the remaining space. */
int rf_right_label(RFUIContext *ui,SDL_Rect frame,const char *title,int size,SDL_Color ink);
void rf_header_link(RFControls *pass,int id,SDL_Rect frame,const char *title,int disabled,int back);
void rf_header_action(RFControls *pass,int id,SDL_Rect frame,const char *title,int disabled);
void rf_text_draw(RFUIContext *ui, const char *text, int x, int y, int width,
                  int size, int lines, int bold, SDL_Color color);
RFState rf_control(RFControls *pass, RFControl control);
void rf_button(RFControls *pass, int id, SDL_Rect frame, const char *title);
#include "ui_toolbar.h"
#endif
