#ifndef RF_FLOOR_TOOLBAR_H
#define RF_FLOOR_TOOLBAR_H

static SDL_Rect floor_view_button(const App *a)
{
  int width=SDL_min(96,a->width-242);
  return (SDL_Rect){a->width-106-width,footer_top(a)+7,width,38};
}

static void floor_round_button(RFControls *pass,SDL_Rect box,int id,const char *title,RFIcon icon,int accent)
{
  RFState state=rf_control(pass,(RFControl){.id=id,.title=title,.frame=box,.style=RF_CUSTOM});
  RFUIContext *ui=pass->paint;
  if (!ui) return;
  const RFTheme *t=ui->theme;
  int x=pass->dx+box.x+box.w/2,y=box.y+box.h/2;
  SDL_Color fill=accent ? t->brass : t->plate;
  if (state!=RF_STATE_NORMAL) fill=chat_mix(fill,t->ink,state==RF_STATE_PRESSED ? .32 : .15);
  rf_circle(ui,x,y,38,fill);
  rf_icon(ui,icon,x,y,accent ? t->dark : t->brass);
}

static void floor_toolbar(App *a,RFControls *pass)
{
  Pane *p=a->pane;
  int w=a->width,y=footer_top(a);
  if (pass->paint) rf_fill(a->renderer,(SDL_Rect){pass->dx,y,w,1},a->theme->edge);
  if (!p->search_on) {
    SDL_Rect view=floor_view_button(a);
    floor_chip(pass,(RFControl){.id=ELEM_F_READ,.title="Mark All Read",
      .frame={10,y+7,SDL_min(144,view.x-18),38}},13,CHIP_ACTION);
    floor_chip(pass,(RFControl){.id=ELEM_VIEW,.title="View",.frame=view,
      .selected=p->list_menu==ELEM_VIEW || p->q.unread},13,CHIP_PICKER);
    floor_round_button(pass,(SDL_Rect){w-100,y+4,44,44},ELEM_NEW_GOAL,"New Goal",RF_ICON_PLUS,1);
    floor_round_button(pass,(SDL_Rect){w-52,y+4,44,44},ELEM_FIND,"Find",RF_ICON_SEARCH,0);
    return;
  }

  SDL_Rect field=search_box(a);
  const char *title=*p->search ? p->search : "Search sessions";
#ifdef RF_PLATFORM_EDITOR
  if (a->text_pane==p) title="";
#endif
  rf_control(pass,(RFControl){.id=ELEM_SEARCH,.frame=field,.style=RF_CUSTOM,.title=title});
  if (pass->paint) {
    const RFTheme *t=a->theme;
    rf_round_fill(pass->paint,(SDL_Rect){pass->dx+8,y+7,w-76,38},t->plate,9,0);
    rf_icon(pass->paint,RF_ICON_SEARCH,pass->dx+23,y+26,t->dim);
    rf_text_draw(pass->paint,title,pass->dx+field.x+4,field.y+9,field.w-8,13,1,0,*p->search ? t->ink : t->dim);
  }
  if (*p->search) {
    RFState state=rf_control(pass,(RFControl){.id=ELEM_CLEAR_SEARCH,.title="Clear search",
      .frame={w-100,y+4,36,44},.style=RF_CUSTOM});
    if (pass->paint) rf_icon(pass->paint,RF_ICON_CLOSE,pass->dx+w-82,y+26,
      state==RF_STATE_NORMAL ? a->theme->dim : a->theme->brass);
  }
  floor_chip(pass,(RFControl){.id=ELEM_FIND,.title="Done",.frame={w-62,y+7,54,38}},13,CHIP_ACTION);
}
#endif
