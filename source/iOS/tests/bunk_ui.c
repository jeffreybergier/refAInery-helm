/* Observe the actual narrow pane after presentation. Never synthesize input
 * here: the driver sends touches through the disposable guest's display. */
#include <SDL.h>
static void report_frame(void *context);
#define SDL_RenderPresent(renderer) (SDL_RenderPresent(renderer), report_frame(app))
#include "main_original.c"
#undef SDL_RenderPresent

// @relation(RF-SWT-BUNK-UI, scope=range_start, role=Test)
static void report_frame(void *context)
{
  App *app=context;
  if (app->multi || app->slide || app->entering) return;
  Pane *p=&app->panes[app->leaf];
  if (p->down || p->lv.fling || p->bunk.agenda.moving || p->bunk.agenda.marking) return;
  BunkView *v=&p->bunk;
  const char *screen="other";
  if (app->leaf==HOME) screen="home";
  else if (p->module==RF_BUNK) {
    if (v->kind==LINK_BUNK) screen="menu";
    else if (v->kind==LINK_CONTACTS) screen="contacts";
    else if (v->kind==LINK_CONTACT) screen="card";
    else if (v->kind==LINK_DAY) screen=v->panel==BUNK_SOURCES ? "sources" : "day";
    else if (v->kind==LINK_OCCURRENCE) screen="event";
  }
  /* Report only recognized synthetic content, never arbitrary text. */
  int reader=bunk_agenda(v) && v->meta.ready ? rf_date_distance(v->today,v->day) : -1;
  if (v->kind==LINK_CONTACT && v->length>=2)
    (void)sscanf(v->lines[1].text,"Reader %d",&reader);
  if (v->kind==LINK_OCCURRENCE &&
      (v->length<2 || strcmp(v->lines[1].text,"Synthetic workshop"))) screen="missing";
  char state[256];
  static char last[sizeof state];
  snprintf(state,sizeof state,"%s %ld %d %d %d %d %d %d\n",screen,p->count,
    (int)p->lv.pos,v->meta.ready,v->meta.stale,bunk_top(v,app->height),bunk_height(v),reader);
  if (strcmp(state,last)) {
    boot("bunk: %s",state);
    strcpy(last,state);
  }
}
// @relation(RF-SWT-BUNK-UI, scope=range_end)
