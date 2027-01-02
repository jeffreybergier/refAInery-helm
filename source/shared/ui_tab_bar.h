#ifndef RF_UI_TAB_BAR_H
#define RF_UI_TAB_BAR_H
// @relation(RF-SW-HELM-037, scope=range_start, role=Implementation)
typedef struct { const char *title; int menu; } RFTab;
/* Return the active tab's frame as the anchor for the shared choice menu. */
static SDL_Rect rf_tab_bar(RFControls *pass,SDL_Rect bar,int base,const RFTab *tabs,int count,int current)
{
  SDL_Rect anchor=bar;
  RFUIContext *ui=pass->paint;
  for (int i=0;i<count;i++) {
    int x=i*bar.w/count,active=i==current,menu=active && tabs[i].menu;
    SDL_Rect b={bar.x+x,bar.y,(i+1)*bar.w/count-x,bar.h};
    if (active) anchor=b;
    RFState state=rf_control(pass,(RFControl){.id=base+i,.frame=b,.style=RF_CUSTOM,
      .title=tabs[i].title,.selected=active});
    if (!ui) continue;
    SDL_Color ink=active || state!=RF_STATE_NORMAL ? ui->theme->brass : ui->theme->ink;
    if (active) rf_fill(ui->renderer,(SDL_Rect){b.x+4,b.y+b.h-3,b.w-8,3},ink);
    if (menu) {
      rf_icon(ui,RF_ICON_DOWN,b.x+b.w-11,b.y+b.h/2,ink);
      b.w-=18;
    }
    rf_center_label(ui,b,tabs[i].title,bar.w/count<90 ? 13 : 15,ink);
  }
  return anchor;
}
// @relation(RF-SW-HELM-037, scope=range_end)
#endif
