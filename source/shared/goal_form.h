#ifndef RF_GOAL_FORM_H
#define RF_GOAL_FORM_H
#include "goal.h"

static const char *const priority_titles[]={"User Initiated","User Interactive","Background"};
static const char *const bound_titles[]={"Unlimited","2 hours","4 hours","8 hours"};
static const char *const level_titles[]={"Off","Minimal","Low","Medium","High","Extra High","Max"};

/* Root first, then only reachable workers with a probed level list. */
static int goal_rows(const RFRoots *r,int *roles)
{
  int n=0;
  for (int root=1;root>=0;--root) for (int i=0;i<r->nroles;++i) {
    if (!goal_reachable(r,i) || !r->roles[i].supported) continue;
    if ((!strcmp(r->ids[r->selected],r->roles[i].id))==root) roles[n++]=i;
  }
  return n;
}

typedef struct { SDL_Rect field, submit; int rows,first,visible,y,roles[RF_ROLE_LIMIT]; } GoalLayout;
static GoalLayout goal_layout(const App *app)
{
  const Pane *p=app->pane;
  GoalLayout g={0};
  int h=app->height,w=app->width;
  g.rows=3+goal_rows(&p->roots,g.roles);
  int bottom=h-54;
  g.submit=(SDL_Rect){12,bottom,w-24,42};
  int space=bottom-58;
  g.visible=SDL_min(g.rows,SDL_max(0,(space-68)/44));
  if (g.visible<g.rows) g.visible=SDL_max(0,(space-100)/44);
  int paging=g.visible<g.rows && g.visible>0;
  g.first=SDL_min(p->goal_first,g.rows-g.visible);
  int field_h=SDL_max(32,space-44*g.visible-(paging ? 36 : 0)-8);
  g.field=(SDL_Rect){12,48,w-24,field_h};
  g.y=g.field.y+field_h+8;
  return g;
}

static int goal_choices(const Pane *p,int id,const char **titles,int *values,int *current)
{
  const RFRoots *r=&p->roots;
  int count=0;
  *current=0;
  if (id==ELEM_ROOT) {
    for (int i=0;i<r->count;++i) titles[count++]=r->names[i];
    *current=r->selected;
  } else if (id==ELEM_PRIORITY || id==ELEM_BOUND) {
    count=id==ELEM_PRIORITY ? 3 : 4;
    for (int i=0;i<count;++i) titles[i]=id==ELEM_PRIORITY ? priority_titles[i] : bound_titles[i];
    *current=id==ELEM_PRIORITY ? r->priority : r->bound;
  } else if (id>=ELEM_LEVEL && id<ELEM_LEVEL+r->nroles) {
    const RFThinkingRole *role=&r->roles[id-ELEM_LEVEL];
    if (role->base<0) { titles[count]="Default"; values[count++]=-1; }
    for (int i=0;i<7;++i) if (role->supported & (1u<<i)) {
      if (i==role->level) *current=count;
      titles[count]=level_titles[i]; values[count++]=i;
    }
  }
  return count;
}
static int goal_choice_count(const Pane *p)
{
  const char *titles[RF_ROOT_LIMIT]; int values[RF_ROOT_LIMIT],current;
  return goal_choices(p,p->list_menu,titles,values,&current);
}
static int goal_row_id(const GoalLayout *g,int row)
{
  return row==0 ? ELEM_ROOT : row==1 ? ELEM_PRIORITY : row==2 ? ELEM_BOUND : ELEM_LEVEL+g->roles[row-3];
}
static SDL_Rect goal_selector(const App *app,const GoalLayout *g,int row)
{
  int x=SDL_min(176,app->width*44/100);
  return (SDL_Rect){x,g->y+44*(row-g->first),app->width-x-12,38};
}
#endif
