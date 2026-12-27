#ifndef RF_ROSTER_H
#define RF_ROSTER_H
#include <SDL2_gfxPrimitives.h>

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
  rf_fill(r, rect, bg);
  if (t == &rf_cleanroom)
    rf_fill(r, (SDL_Rect){rect.x+52,rect.y+rect.h-1,rect.w-52,1}, t->edge);
  if (state == RF_STATE_PRESSED)
    rf_fill(r, (SDL_Rect){rect.x,rect.y+9,2,rect.h-18}, t->brass);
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
    disc(r,x+13,y+12,6,bg);
    disc(r,x+13,y+12,4,t->brass);
  }
}
#endif
