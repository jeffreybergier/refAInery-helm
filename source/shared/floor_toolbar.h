#ifndef RF_FLOOR_TOOLBAR_H
#define RF_FLOOR_TOOLBAR_H

static SDL_Rect floor_view_button(const App *a)
{
  SDL_Rect row=toolbar_box(a),view=rf_bar_trailing(row,1);
  int end=view.x-RF_BAR_GAP;
  view.w=SDL_min(96,end-row.x-116-RF_BAR_GAP);
  view.x=end-view.w;
  return view;
}

static void floor_toolbar(App *a,RFControls *pass)
{
  Pane *p=a->pane;
  SDL_Rect row=toolbar_box(a);
  if (p->search_on) {
    int native=0;
#ifdef RF_PLATFORM_EDITOR
    native=a->text_pane==p;
#endif
    rf_bar_search(pass,row,ELEM_SEARCH,ELEM_CLEAR_SEARCH,ELEM_FIND,p->search,"Search sessions",native);
    return;
  }
  SDL_Rect view=floor_view_button(a),read=row;
  read.w=SDL_min(144,view.x-row.x-RF_BAR_GAP);
  rf_button(pass,ELEM_F_READ,read,"Mark All Read");
  rf_control(pass,(RFControl){.id=ELEM_VIEW,.title="View",.frame=view,.style=RF_SELECTOR,
    .selected=p->list_menu==ELEM_VIEW || p->q.unread});
  rf_control(pass,(RFControl){.id=ELEM_FIND,.title="Find",.frame=rf_bar_trailing(row,1),
    .style=RF_ROUND,.icon=RF_ICON_SEARCH});
  rf_control(pass,(RFControl){.id=ELEM_NEW_GOAL,.title="New Goal",.frame=rf_bar_trailing(row,0),
    .style=RF_PRIMARY_ROUND,.icon=RF_ICON_PLUS});
}
#endif
