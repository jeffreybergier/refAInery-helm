#ifndef RF_ACTION_SHEET_H
#define RF_ACTION_SHEET_H

/* A pane owns its commands; this component owns their placement and dismissal. */
typedef struct {
  int id;
  const char *title;
  int danger,disabled,checked;
} RFActionItem;

typedef struct {
  const char *heading;
  int dismiss,count;
  RFActionItem items[8];
} RFActionSheet;

enum { ACTION_MARGIN=12, ACTION_HEADER=44, ACTION_ROW=46, ACTION_GAP=8 };
typedef struct {
  SDL_Rect group,body,dismiss;
  int overflow;
} RFActionLayout;

static RFActionLayout action_layout(const App *a,const RFActionSheet *sheet)
{
  int count=sheet->count;
  int width=a->width-2*ACTION_MARGIN, bottom=a->height-ACTION_MARGIN;
  SDL_Rect dismiss={ACTION_MARGIN,bottom-ACTION_ROW,width,ACTION_ROW};
  int end=dismiss.y-ACTION_GAP;
  int header=sheet->heading && *sheet->heading ?
    SDL_min(ACTION_HEADER,SDL_max(0,end-ACTION_MARGIN-ACTION_ROW)) : 0;
  int height=SDL_max(0,SDL_min(count*ACTION_ROW,end-ACTION_MARGIN-header));
  SDL_Rect body={ACTION_MARGIN,end-height,width,height};
  SDL_Rect group={body.x,body.y-header,width,height+header};
  return (RFActionLayout){group,body,dismiss,count*ACTION_ROW-height};
}

/* Alerts share the same ink centering. Clip only the hit target, never
 * recenter the label in the visible fraction of a scrolling row. */
static void action_item(App *a,RFControls *pass,SDL_Rect row,SDL_Rect hit,RFActionItem item)
{
  RFState state=rf_control(pass,(RFControl){.id=item.id,.title=item.title,.frame=hit,.style=RF_CUSTOM,
    .disabled=item.disabled,.selected=item.checked});
  if (!pass->paint) return;
  if (state!=RF_STATE_NORMAL) rf_fill(a->renderer,row,a->theme->edge);
  SDL_Color ink=a->theme->brass;
  if (item.danger) ink=a->theme==&rf_cleanroom ? (SDL_Color){182,36,56,255} : (SDL_Color){255,133,139,255};
  if (item.disabled) ink=a->theme->dim;
  if (item.checked) {
    rf_icon(&a->ui,RF_ICON_CHECK,row.x+row.w-18,row.y+row.h/2,ink);
    row.x+=32; row.w-=64;
  }
  rf_center_label(&a->ui,row,item.title,15,ink);
}

static void action_row(App *a,RFControls *pass,SDL_Rect row,int id,const char *title,int danger,int disabled)
{
  action_item(a,pass,row,row,(RFActionItem){.id=id,.title=title,.danger=danger,.disabled=disabled});
}

static void action_sheet(App *a,RFControls *pass,const RFActionSheet *sheet)
{
  RFActionLayout g=action_layout(a,sheet);
  SDL_Rect bounds=g.group;
  bounds.h+=ACTION_GAP+ACTION_ROW;
  backdrop(a,pass,bounds,sheet->dismiss);
  if (pass->paint) {
    surface(a,g.group,4,0);
    surface(a,g.dismiss,4,0);
    SDL_Rect header=g.group;
    header.h-=g.body.h;
    if (header.h>=22) rf_center_label(&a->ui,header,sheet->heading,14,a->theme->ink);
  }
  action_row(a,pass,g.dismiss,sheet->dismiss,"Dismiss",0,0);
  if (!body_begin(a,pass,g.body)) return;
  const RFTouch *touch=&a->pane->presentation.touch;
  int shift=touch->kind==PRESENT_ACTIONS ? touch->shift : 0;
  if (!touch->down && !touch->view.fling) shift=SDL_max(0,SDL_min(shift,g.overflow));
  SDL_Rect row={g.body.x,g.body.y-shift,g.body.w,ACTION_ROW};
  for (int i=0;i<sheet->count;++i,row.y+=ACTION_ROW) {
    SDL_Rect hit;
    if (!SDL_IntersectRect(&row,&g.body,&hit)) continue;
    action_item(a,pass,row,hit,sheet->items[i]);
    if (pass->paint) rf_fill(a->renderer,(SDL_Rect){row.x,row.y,row.w,1},a->theme->edge);
  }
  body_end(a,pass);
}
#endif
