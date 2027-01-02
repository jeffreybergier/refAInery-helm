#ifndef RF_FLOOR_COLLECTIONS_H
#define RF_FLOOR_COLLECTIONS_H

static const struct {
  RFSessionScope scope;
  const char *title;
  RFIcon icon;
} floor_collections[]={
  {RF_SCOPE_PROGRESS,"In Progress",RF_ICON_CLOCK},
  {RF_SCOPE_MANAGED,"Managed Sessions",RF_ICON_ATOM},
  {RF_SCOPE_PI,"Pi Sessions",RF_ICON_TERMINAL},
  {RF_SCOPE_ALL,"All Sessions",RF_ICON_LIST}
};

static void floor_collection_draw(App *app,const Pane *p,int row,int x,int y,int width,RFState state)
{
  if (row<0 || row>=(int)SDL_arraysize(floor_collections)) return;
  const Pane *child=cell_destination(app,p);
  RFSessionScope scope=floor_collections[row].scope;
  int count=p->smodel.badges[scope];
  char value[16];
  snprintf(value,sizeof value,"%d",count);
  RFCell cell={.style=RF_CELL_STANDARD,.title=floor_collections[row].title,
    .image=CELL_SYMBOL,.icon=floor_collections[row].icon,.emphasized=1,
    .value=count ? value : NULL,.selected=child && child->q.scope==scope,
    .accessory=CELL_DISCLOSE};
  rf_cell_draw(&app->ui,(SDL_Rect){x,y,width,RF_CELL_HEIGHT},cell,state);
}
#endif
