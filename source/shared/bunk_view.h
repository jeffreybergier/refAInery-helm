#ifndef RF_BUNK_VIEW_H
#define RF_BUNK_VIEW_H
#include "bunk_data.h"
// @relation(RF-SW-BUNK-UI, scope=range_start, role=Implementation)
static const char *const bunk_months[]={
  "January","February","March","April","May","June",
  "July","August","September","October","November","December"
};

static const char *bunk_heading(const BunkView *v)
{
  switch (v->kind) {
    case LINK_CONTACTS: return "Contacts";
    case LINK_CONTACT: return *v->title ? v->title : "Contact";
    case LINK_DAY: return "Calendar";
    case LINK_OCCURRENCE: return *v->title ? v->title : "Event";
    default: return "BUNK";
  }
}

static void bunk_button(RFControls *pass,int id,int x,int y,int w,const char *label)
{
  SDL_Rect box={x,y,w,36};
  RFState state=rf_control(pass,(RFControl){.id=id,.frame=box,.style=RF_CUSTOM,.title=label});
  if (!pass->paint) return;
  const RFTheme *t=pass->paint->theme;
  box.x+=pass->dx;
  if (state!=RF_STATE_NORMAL) rf_round_fill(pass->paint,box,t->plate,8,0);
  SDL_Color ink=state==RF_STATE_PRESSED ? t->signal : t->brass;
  if (id==BUNK_PREV || id==BUNK_NEXT)
    rf_icon(pass->paint,id==BUNK_PREV ? RF_ICON_PREVIOUS : RF_ICON_NEXT,box.x+w/2,y+18,ink);
  else if (id==BUNK_INDEX)
    rf_text_icon(pass->paint,"Sections",box.x+18,y+9,w-18,14,1,ink,RF_ICON_CARET);
  else rf_center_label(pass->paint,box,label,14,ink);
}

static void bunk_dot(App *a,int x,int y,SDL_Color color,int radius)
{
  rf_circle(&a->ui,x,y,2*radius+3,a->theme->dim);
  rf_circle(&a->ui,x,y,2*radius+1,color);
}

static void bunk_grid(App *a,RFControls *pass,BunkView *v)
{
  static const char *const days[]={"Su","Mo","Tu","We","Th","Fr","Sa"};
  int w=a->width,x=pass->dx,y=NAV_BAR_H;
  const RFTheme *t=a->theme;
  char label[64];
  int compact=a->height<400;
  int wide=w>=488, arrow=SDL_min(44,32+(w-320)/6);
  int sources=SDL_min(110,84+(w-320)/6),week=wide ? 82 : 36,today=wide ? 64 : 54;
  int next=w-sources-week-today-arrow;
  snprintf(label,sizeof label,wide ? "%s %d" : "%.3s %d",bunk_months[v->day.month-1],v->day.year);
  bunk_button(pass,BUNK_PREV,0,y,arrow,"‹");
  bunk_button(pass,BUNK_MONTH,arrow,y,next-arrow,label);
  bunk_button(pass,BUNK_NEXT,next,y,arrow,"›");
  bunk_button(pass,BUNK_TODAY,next+arrow,y,today,"Today");
  bunk_button(pass,BUNK_WEEK,w-sources-week,y,week,v->monday ? (wide ? "Mon first" : "Mo") : (wide ? "Sun first" : "Su"));
  bunk_button(pass,BUNK_CALENDARS,w-sources,y,sources,"Calendars");
  y+=36;
  if (pass->paint) for (int i=0;i<7;i++) {
    SDL_Rect box={x+i*w/7,y,w/7,bunk_weekday_height(a->height)};
    rf_center_label(&a->ui,box,days[(i+v->monday)%7],12,t->dim);
  }
  SDL_Rect marker=v->agenda.marker;
  marker.x+=x+2; marker.y++; marker.w-=4; marker.h-=2;
  if (pass->paint) rf_round_fill(&a->ui,marker,t->brass,6,0);
  for (int i=0;i<v->days;i++) {
    SDL_Rect box=bunk_cell(w,a->height,v->days,i);
    int h=box.h;
    RFCivil d=v->grid[i];
    snprintf(label,sizeof label,"%d",d.day);
    RFState state=rf_control(pass,(RFControl){.id=BUNK_DAY+i,.frame=box,.style=RF_CUSTOM,.title=label});
    if (!pass->paint) continue;
    box.x+=x;
    /* Text changes contrast as the moving tile passes behind its center. */
    int selected=abs(box.x+box.w/2-marker.x-marker.w/2)<marker.w/2 &&
      abs(box.y+box.h/2-marker.y-marker.h/2)<marker.h/2;
    int today=!rf_date_compare(d,v->today);
    SDL_Rect tile={box.x+2,box.y+1,box.w-4,h-2};
    if (!selected && state!=RF_STATE_NORMAL) rf_round_fill(&a->ui,tile,t->plate,6,0);
    SDL_Color ink=selected ? t->soot : d.month!=v->day.month || !bunk_covered(v,d) ? t->dim : t->ink;
    if (today) rf_ring(a->renderer,tile,selected ? t->ink : t->brass,255);
    box.h-=h<27 ? 4 : 7;
    rf_center_label(&a->ui,box,label,h<27 ? 12 : 15,ink);
    int n=v->dots[i],r=h<27 ? 1 : 2;
    for (int j=0;j<n;j++) bunk_dot(a,box.x+box.w/2+7*j-7*(n-1)/2,
      box.y+h-r-(h<27 ? 2 : 5),v->colors[i][j],r);
  }
  if (!pass->paint) return;
  y=bunk_grid_header(a->height)+bunk_grid_height(a->height);
  rf_fill(a->renderer,(SDL_Rect){x,y,w,bunk_agenda_heading_height(a->height)},t->dark);
  char iso[11];
  rf_date_format(v->day,iso);
  snprintf(label,sizeof label,"%s   ·   %s",days[rf_date_weekday(v->day)],iso);
  rf_text_draw(&a->ui,label,x+16,y+(compact ? 0 : 4),w-32,compact ? 12 : 14,1,1,t->ink);
}

static void bunk_controls(App *a,RFControls *pass,Pane *p,int top,int height)
{
  BunkView *v=&p->bunk;
  int w=a->width,y=NAV_BAR_H;
  if (v->kind==LINK_BUNK) return;
  if (v->meta.ready && v->valid) {
    if (v->panel!=BUNK_MAIN) {
      bunk_button(pass,BUNK_DONE,w-70,y,68,"Done");
      if (v->panel==BUNK_SOURCES) {
        bunk_button(pass,BUNK_SHOW,0,y,(w-70)/2,"Show All");
        bunk_button(pass,BUNK_HIDE,(w-70)/2,y,(w-70)/2,"Hide All");
      } else if (v->panel==BUNK_MONTHS) {
        char year[16]; snprintf(year,sizeof year,"%d",v->year);
        bunk_button(pass,BUNK_PREV,0,y,48,"‹");
        bunk_button(pass,BUNK_NEXT,w-118,y,48,"›");
        if (pass->paint) rf_center_label(&a->ui,(SDL_Rect){pass->dx+48,y,w-166,36},year,16,a->theme->ink);
      } else if (pass->paint)
        rf_label(&a->ui,"Jump to section",pass->dx+16,y+9,w-90,1,RF_NOTE_MUTED);
    } else if (v->kind==LINK_CONTACTS) {
      char count[40]; snprintf(count,sizeof count,"%ld contacts",p->count);
      if (pass->paint) rf_label(&a->ui,count,pass->dx+16,y+9,w-136,1,RF_NOTE_MUTED);
      bunk_button(pass,BUNK_INDEX,w-120,y,116,"Sections ↓");
    } else if (v->kind==LINK_DAY) bunk_grid(a,pass,v);
  }
  if (pass->paint && v->message) {
    SDL_Rect area={pass->dx+10,top,w-20,height};
    rf_center_label(&a->ui,area,v->message,15,a->theme->dim);
  }
}

static void bunk_draw(App *a,Pane *p,int row,int x,int y,int w,RFState state)
{
  BunkView *v=&p->bunk;
  const RFTheme *t=a->theme;
  int h=bunk_height(v);
  BunkRow *r=bunk_at(v,row);
  int selected=r && *r->id && !strcmp(v->selected,r->id) &&
    (!bunk_agenda(v) || !rf_date_compare(v->agenda.selected,r->date));
  if (r && bunk_agenda(v) && !*r->id) {
    char date[11]; rf_date_format(r->date,date);
    rf_fill(a->renderer,(SDL_Rect){x,y,w,1},t->edge);
    rf_center_label(&a->ui,(SDL_Rect){x,y,112,BUNK_EMPTY_H},date,13,t->dim);
    rf_center_label(&a->ui,(SDL_Rect){x+112,y,w-112,BUNK_EMPTY_H},"No events",14,t->dim);
    return;
  }
  if (selected || state!=RF_STATE_NORMAL)
    rf_fill(a->renderer,(SDL_Rect){x,y,w,h},state==RF_STATE_PRESSED ? t->edge : t->plate);
  if (selected) rf_fill(a->renderer,(SDL_Rect){x,y,4,h},t->brass);
  if (bunk_detail(v)) {
    if (row<0 || row>=v->length) return;
    BunkLine *line=&v->lines[row];
    int copy=line->label && v->kind==LINK_CONTACT;
    if (line->label) rf_fill(a->renderer,(SDL_Rect){x+16,y,w-32,1},t->edge);
    rf_text_draw(&a->ui,line->text,x+16,y+4,w-32-(copy ? 64 : 0),
      line->label ? 14 : 16,1,line->label,line->label ? t->brass : t->ink);
    if (copy) rf_right_label(&a->ui,(SDL_Rect){x+w-76,y,58,h},"Copy",14,t->brass);
    return;
  }
  rf_fill(a->renderer,(SDL_Rect){x+16,y+h-1,w-32,1},t->edge);
  if (v->kind==LINK_BUNK) {
    rf_label(&a->ui,row ? "Calendar" : "Contacts",x+20,y+17,w-68,1,RF_ROW_TITLE);
    rf_icon(&a->ui,RF_ICON_NEXT,x+w-28,y+h/2,t->brass);
    return;
  }
  if (v->panel==BUNK_MONTHS) {
    if (row<0 || row>=12) return;
    rf_label(&a->ui,bunk_months[row],x+18,y+12,w-60,1,RF_BODY);
    if (row+1==v->day.month && v->year==v->day.year) rf_icon(&a->ui,RF_ICON_CHECK,x+w-26,y+h/2,t->brass);
    return;
  }
  if (!r) return;
  if (v->panel!=BUNK_MAIN) {
    if (v->panel==BUNK_SOURCES) {
      bunk_dot(a,x+20,y+h/2,r->color,6);
      if (r->visible) rf_icon(&a->ui,RF_ICON_CHECK,x+w-26,y+h/2,t->brass);
    }
    rf_label(&a->ui,r->title,x+40,y+12,w-88,1,RF_BODY);
    return;
  }
  rf_icon(&a->ui,RF_ICON_NEXT,x+w-26,y+h/2,t->brass);
  if (v->kind==LINK_CONTACTS) {
    BunkRow *prev=bunk_at(v,row-1);
    if (!prev || strcmp(prev->section,r->section))
      rf_center_label(&a->ui,(SDL_Rect){x+4,y,70,h},r->section,14,t->brass);
    rf_label(&a->ui,r->title,x+78,y+7,w-120,1,RF_ROW_TITLE);
    rf_label(&a->ui,r->sub,x+78,y+33,w-120,1,RF_CAPTION);
  } else {
    char info[512];
    int index=rf_date_distance(v->meta.first,r->date);
    if (row==v->agenda.dates[index].first) {
      rf_fill(a->renderer,(SDL_Rect){x,y,w,1},t->dim);
      snprintf(info,sizeof info,"%.3s",bunk_months[r->date.month-1]);
      rf_center_label(&a->ui,(SDL_Rect){x,y+6,46,17},info,12,t->dim);
      snprintf(info,sizeof info,"%d",r->date.day);
      rf_center_label(&a->ui,(SDL_Rect){x,y+23,46,24},info,18,t->brass);
    }
    snprintf(info,sizeof info,"%s  ·  %s",r->time,r->sub);
    int inset=r->recurring ? 18 : 0;
    if (r->recurring) rf_icon(&a->ui,RF_ICON_RECURRING,x+70,y+37,t->ink);
    bunk_dot(a,x+52,y+17,r->color,4);
    rf_label(&a->ui,*r->title ? r->title : "Untitled event",x+64,y+4,w-102,1,RF_ROW_TITLE);
    rf_label(&a->ui,info,x+64+inset,y+28,w-102-inset,1,RF_NOTE);
    if (*r->place) rf_label(&a->ui,r->place,x+64,y+49,w-102,1,RF_CAPTION);
  }
}
// @relation(RF-SW-BUNK-UI, scope=range_end)
#endif
