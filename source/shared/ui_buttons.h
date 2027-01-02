#ifndef RF_UI_BUTTONS_H
#define RF_UI_BUTTONS_H

/* Called only by rf_control, after hit testing and semantic observation.
 * Insets affect the painted face, never the interactive frame. */
static void paint_button(RFUIContext *ui,RFControl c,SDL_Rect box,RFState state)
{
  const RFTheme *t=ui->theme;
  int x=box.x+box.w/2,y=box.y+box.h/2;
  if (c.style==RF_STATUS) {
    SDL_Color tint=c.tint.a ? c.tint : t->brass;
    SDL_Rect face={box.x+6,box.y+box.h-30,box.w-12,24};
    double blend=state==RF_STATE_PRESSED ? .35 : state==RF_STATE_HOVER ? .23 : .14;
    rf_round_fill(ui,face,rf_mix(t->soot,tint,blend),7,0);
    rf_center_label(ui,face,c.title,12,tint);
    return;
  }
  int plain=c.style==RF_PLAIN || c.style==RF_PLAIN_ICON;
  int tab=c.style==RF_TAB || c.style==RF_TIER;
  int size=c.size ? c.size : c.style==RF_COMPACT ? 12 : 13;
  SDL_Color ink=tab && !c.selected ? t->ink : t->brass;
  if (c.disabled && c.style!=RF_TIER) ink=t->dim;
  if (c.style==RF_ROUND || c.style==RF_PRIMARY_ROUND) {
    int primary=c.style==RF_PRIMARY_ROUND;
    SDL_Color fill=c.disabled ? t->edge : primary ? t->brass : t->plate;
    if (state!=RF_STATE_NORMAL) fill=rf_mix(fill,t->ink,state==RF_STATE_PRESSED ? .32 : .15);
    int diameter=SDL_min(RF_BAR_FACE,SDL_min(box.w,box.h));
    rf_circle(ui,x,y,diameter,fill);
    rf_icon(ui,c.icon,x-(c.icon==RF_ICON_SEND),y,primary && !c.disabled ? t->dark : ink);
    return;
  }
  if (plain) {
    if (state!=RF_STATE_NORMAL) rf_round_fill(ui,box,t->plate,RF_BAR_RADIUS,0);
    if (state==RF_STATE_PRESSED) ink=t->signal;
  } else {
    if (box.h==RF_BAR_TARGET) { box.y=y-RF_BAR_FACE/2; box.h=RF_BAR_FACE; }
    /* Pending tiers lock input, but retain the committed selection. */
    rf_round_fill(ui,box,c.selected || state!=RF_STATE_NORMAL ? t->edge : t->plate,RF_BAR_RADIUS,0);
  }
  if (c.style==RF_PLAIN_ICON) {
    rf_icon(ui,c.icon,x,y,ink);
  } else if (c.style==RF_ICON_LABEL) {
    rf_icon(ui,c.icon,x,y-9,ink);
    rf_center_label(ui,(SDL_Rect){box.x+1,y+4,box.w-2,18},c.title,box.w<60 ? 11 : 12,ink);
  } else if (c.icon_label) {
    /* Center the whole run, retaining the Font Awesome suffix on truncation. */
    int side=rf_icon_size(c.trailing_icon),gap=4,center=x-(side+gap)/2;
    int half=draw_text(ui,c.icon_label,center,y,box.w-16-side-gap,size,1,1,ink,ALIGN_CENTER);
    if (half) rf_icon(ui,c.trailing_icon,center+half+gap+side/2,y,ink);
  } else {
    int pad=4;
    if (c.style==RF_SELECTOR) {
      if (box.w<100 && c.size && c.size<=12) {
        /* Reserve only the trailing edge for the caret in dense toolbars. */
        rf_icon(ui,RF_ICON_CARET,box.x+box.w-9,y,ink);
        box.w-=14;
        pad=2;
      } else {
        rf_icon(ui,RF_ICON_CARET,box.x+box.w-12,y,ink);
        pad=box.w<90 ? 16 : 20;
      }
    } else if (c.style==RF_CHECKBOX) {
      if (c.selected && !c.disabled) ink=t->signal;
      rf_icon(ui,c.selected ? RF_ICON_BOX_CHECKED : RF_ICON_BOX,box.x+12,y,ink);
      box.x+=18; box.w-=18;
    }
    box.x+=pad; box.w-=2*pad;
    if (box.w>0) rf_center_label(ui,box,c.title,size,ink);
  }
}
#endif
