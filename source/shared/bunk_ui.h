#ifndef RF_BUNK_UI_H
#define RF_BUNK_UI_H
#include "helm_date.h"

// @relation(RF-SW-BUNK-UI, scope=range_start, role=Implementation)
enum {
  ELEM_BUNK=1800, BUNK_INDEX, BUNK_WEEK, BUNK_CALENDARS, BUNK_PREV, BUNK_NEXT,
  BUNK_TODAY, BUNK_MONTH, BUNK_SHOW, BUNK_HIDE, BUNK_DONE, BUNK_DAY
};
typedef enum { BUNK_MAIN, BUNK_SECTIONS, BUNK_SOURCES, BUNK_MONTHS } BunkPanel;

typedef struct {
  char id[65], title[384], sub[384], place[384], section[10], time[64];
  int visible, recurring, jump;
  SDL_Color color;
} BunkRow;

typedef struct {
  char *text;
  int ordinal, label;
} BunkLine;

typedef struct {
  int ready, stale, failed, denied;
  sqlite3_int64 revision;
  RFCivil first, last;
} BunkMeta;

typedef struct {
  RFDestination kind;
  BunkPanel panel;
  BunkMeta meta;
  RFCivil day, today, grid[42];
  int days, monday, year, dots[42];
  SDL_Color colors[42][4];
  double saved;
  char selected[65];
  const char *message, *hint;
  int valid, width, first, n, locate;
  BunkRow *rows;
  BunkLine *lines;
  int length, capacity;
} BunkView;

static void bunk_clear(BunkView *v)
{
  for (int i=0;i<v->length;i++) free(v->lines[i].text);
  free(v->lines);
  free(v->rows);
  v->rows=NULL;
  v->lines=NULL;
  v->length=v->capacity=v->first=v->n=v->valid=0;
  memset(v->dots,0,sizeof v->dots);
}

static int bunk_detail(const BunkView *v)
{
  return v->kind==LINK_CONTACT || v->kind==LINK_OCCURRENCE;
}

enum { BUNK_FOOTER_H=24, BUNK_AGENDA_ROW_H=86 };

static int bunk_height(const BunkView *v)
{
  if (v->panel!=BUNK_MAIN) return 48;
  if (bunk_detail(v)) return 28;
  return v->kind==LINK_DAY ? BUNK_AGENDA_ROW_H : RF_CELL_HEIGHT;
}

static int bunk_weekday_height(int height) { return height<400 ? 16 : 24; }
static int bunk_agenda_heading_height(int height) { return height<400 ? 16 : 26; }

static int bunk_grid_header(int height)
{
  return NAV_BAR_H+(height<400 ? 36 : 72)+bunk_weekday_height(height);
}

static int bunk_cell_height(int height,int days)
{
  int room=height-bunk_grid_header(height)-bunk_agenda_heading_height(height)-
    BUNK_FOOTER_H-BUNK_AGENDA_ROW_H;
  return SDL_max(16,SDL_min(48,room/SDL_max(1,days/7)));
}

static int bunk_top(const BunkView *v,int height)
{
  if (v->panel!=BUNK_MAIN || v->kind==LINK_CONTACTS) return NAV_BAR_H+40;
  if (v->kind!=LINK_DAY) return NAV_BAR_H;
  return bunk_grid_header(height)+(v->days/7)*bunk_cell_height(height,v->days)+
    bunk_agenda_heading_height(height);
}
// @relation(RF-SW-BUNK-UI, scope=range_end)
#endif
