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
  RFCivil date;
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

/* One summary per covered civil date. Occurrence payloads stay windowed. */
typedef struct {
  int first, count, source, dots;
  SDL_Color colors[4];
} BunkDate;

typedef struct {
  BunkDate *dates;
  int length, events, empty, hidden, seek, height;
  double inset, from, to;
  char anchor[65];
  int moving, marking;
  Uint32 started, marked;
  SDL_Rect marker, origin, target;
  RFCivil selected;
} BunkAgenda;

typedef struct {
  RFDestination kind;
  BunkPanel panel;
  BunkMeta meta;
  BunkAgenda agenda;
  RFCivil day, today, grid[42];
  int days, monday, year, dots[42];
  SDL_Color colors[42][4];
  double saved;
  char selected[65];
  const char *message;
  char title[RF_TITLE_SIZE], date[11];
  int valid, width, first, n, locate;
  BunkRow *rows;
  BunkLine *lines;
  int length, capacity;
} BunkView;

static void bunk_clear(BunkView *v)
{
  for (int i=0;i<v->length;i++) free(v->lines[i].text);
  v->title[0]=v->date[0]=0;
  free(v->lines);
  free(v->rows);
  free(v->agenda.dates);
  v->agenda.dates=NULL;
  v->agenda.length=v->agenda.events=v->agenda.moving=v->agenda.marking=0;
  v->rows=NULL;
  v->lines=NULL;
  v->length=v->capacity=v->first=v->n=v->valid=0;
  memset(v->dots,0,sizeof v->dots);
}

static int bunk_detail(const BunkView *v)
{
  return v->kind==LINK_CONTACT || v->kind==LINK_OCCURRENCE;
}

enum { BUNK_AGENDA_ROW_H=74, BUNK_EMPTY_H=40 };

static int bunk_agenda(const BunkView *v)
{ return v->kind==LINK_DAY && v->panel==BUNK_MAIN; }

static int bunk_height(const BunkView *v)
{
  if (v->panel!=BUNK_MAIN) return 48;
  if (bunk_detail(v)) return 28;
  return v->kind==LINK_DAY ? BUNK_AGENDA_ROW_H : RF_CELL_HEIGHT;
}

static int bunk_weekday_height(int height) { return height<400 ? 16 : 18; }
static int bunk_agenda_heading_height(int height) { return height<400 ? 16 : 24; }

static int bunk_grid_header(int height)
{
  return NAV_BAR_H+36+bunk_weekday_height(height);
}

/* Keep the same scroll viewport as the month crosses a week-count boundary. */
static int bunk_grid_height(int height)
{
  return SDL_max(96,SDL_min(240,(height/3)/12*12));
}

static inline SDL_Rect bunk_cell(int w,int height,int days,int i)
{
  int col=i%7,week=i/7,n=days/7,h=bunk_grid_height(height);
  return (SDL_Rect){col*w/7,bunk_grid_header(height)+week*h/n,
    (col+1)*w/7-col*w/7,(week+1)*h/n-week*h/n};
}

static int bunk_top(const BunkView *v,int height)
{
  if (v->panel!=BUNK_MAIN || v->kind==LINK_CONTACTS) return NAV_BAR_H+40;
  if (v->kind!=LINK_DAY) return NAV_BAR_H;
  return bunk_grid_header(height)+bunk_grid_height(height)+
    bunk_agenda_heading_height(height);
}
// @relation(RF-SW-BUNK-UI, scope=range_end)
#endif
