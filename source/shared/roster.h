#ifndef RF_ROSTER_H
#define RF_ROSTER_H
#include <SDL2_gfxPrimitives.h>

/* Provider is presentation metadata, never part of an address or a draft key. */
static const char *service_badge(const RFThread *row, const char *filter)
{
  if (*filter || !*row->provider) return NULL;
  for (int i = 1; i < 4; ++i)
    if (!SDL_strcasecmp(row->provider, service_values[i])) return service_labels[i];
  return row->provider;
}

static const char *conversation_name(const RFThread *row, char *out)
{
  const char *label = service_badge(row, "");
  if (!label) return row->title;
  char suffix[RF_SMALL_SIZE + 4];
  snprintf(suffix, sizeof suffix, " (%s)", label);
  size_t n = strlen(row->title), tail = strlen(suffix);
  if (n <= tail || SDL_strcasecmp(row->title + n - tail, suffix)) return row->title;
  memcpy(out, row->title, n - tail);
  out[n - tail] = 0;
  return out;
}

/* List, search results and participant picker share a leading identity,
 * two text baselines and a separate unread marker. */
static void disc(SDL_Renderer *r, int x, int y, int radius, SDL_Color c)
{
  filledCircleRGBA(r, x, y, radius, c.r, c.g, c.b, 255);
  aacircleRGBA(r, x, y, radius, c.r, c.g, c.b, 255);
  SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE);
}

static void identity(App *app, SDL_Rect rect, RFState state, const char *name,
                     int agent, int unread)
{
  SDL_Renderer *r = app->renderer;
  const RFTheme *t = app->theme;
  int x = rect.x + 22, y = rect.y + rect.h / 2;
  SDL_Color bg = state == RF_STATE_NORMAL ? t->soot : t->plate;
  if (unread) {
    bg = t == &rf_cleanroom ? (SDL_Color){224,239,255,255} : (SDL_Color){64,45,57,255};
    if (state != RF_STATE_NORMAL) bg = t->edge;
  }
  rf_fill(r, rect, bg);
  if (t == &rf_cleanroom)
    rf_fill(r, (SDL_Rect){rect.x+52,rect.y+rect.h-1,rect.w-52,1}, t->edge);
  if (unread || state == RF_STATE_PRESSED)
    rf_fill(r, (SDL_Rect){rect.x-5,rect.y+2,4,rect.h-4}, t->brass);
  if (agent) {
    disc(r,x,y,18,t == &rf_cleanroom ? (SDL_Color){221,235,255,255} : (SDL_Color){67,46,54,255});
    rf_fill(r,(SDL_Rect){x-1,y-8,2,7},t->brass);
    disc(r,x,y-9,2,t->brass);
    disc(r,x-4,y+1,6,t->brass);
    disc(r,x+4,y+1,6,t->brass);
    rf_fill(r,(SDL_Rect){x-4,y-5,8,13},t->brass);
    disc(r,x-4,y+1,2,t->soot);
    disc(r,x+4,y+1,2,t->soot);
  } else {
    unsigned hash = 0;
    for (const char *s=name; *s; ++s) hash = hash*31 + (unsigned char)*s;
    SDL_Color tint = t == &rf_cleanroom ? (SDL_Color){211,237,232,255} : (SDL_Color){38,68,73,255};
    disc(r,x,y,18,hash % 2 ? tint : t->edge);
    char initials[48] = "?";
    size_t n = text_cluster(name,strlen(name));
    if (n && n < sizeof initials) {
      memcpy(initials,name,n);
      const char *last = strrchr(name,' ');
      if (n == 1 && last && last[1] && (unsigned char)last[1] < 128) initials[n++] = last[1];
      initials[n] = 0;
    }
    rf_label(&app->ui,initials,x-(n==1?5:9),y-8,25,1,RF_DETAIL_TITLE);
  }
  if (unread) {
    disc(r,x+13,y+12,8,bg);
    disc(r,x+13,y+12,6,t->brass);
  }
}
#endif
