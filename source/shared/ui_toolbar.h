#ifndef RF_UI_TOOLBAR_H
#define RF_UI_TOOLBAR_H

/* Pane-local geometry, shared by paint, hit testing and menu anchors.
 * A stacked row shares the previous row's bottom padding. */
enum {
  RF_BAR_MARGIN=10, RF_BAR_GAP=8, RF_BAR_PAD=4, RF_BAR_TARGET=44,
  RF_BAR_FACE=38, RF_BAR_RADIUS=7, RF_BAR_HEIGHT=RF_BAR_TARGET+2*RF_BAR_PAD,
  RF_BAR_STEP=RF_BAR_HEIGHT-RF_BAR_PAD, RF_BAR_CAPTION_STEP=56
};

static inline SDL_Rect rf_bar_row(int width,int top)
{
  return (SDL_Rect){RF_BAR_MARGIN,top+RF_BAR_PAD,width-2*RF_BAR_MARGIN,RF_BAR_TARGET};
}

/* Divide the full span before rounding so odd widths keep both margins. */
static inline SDL_Rect rf_bar_slot(SDL_Rect row,int index,int count)
{
  int gap=count>3 ? RF_BAR_GAP/2 : RF_BAR_GAP;
  int span=row.w+gap,left=index*span/count;
  row.x+=left;
  row.w=(index+1)*span/count-left-gap;
  return row;
}

static inline SDL_Rect rf_bar_trailing(SDL_Rect row,int index)
{
  row.x+=row.w-RF_BAR_TARGET-index*RF_BAR_STEP;
  row.w=RF_BAR_TARGET;
  return row;
}

/* Keep native editors clear of the leading glyph, clear button and Done. */
static inline SDL_Rect rf_bar_search_field(SDL_Rect row)
{
  return (SDL_Rect){row.x+28,row.y+5,row.w-28-36-60,34};
}

static inline void rf_bar_search(RFControls *pass,SDL_Rect row,int field_id,int clear_id,int done_id,
                                 const char *text,const char *placeholder,int native)
{
  SDL_Rect field=rf_bar_search_field(row);
  const char *title=native ? "" : *text ? text : placeholder;
  rf_control(pass,(RFControl){.id=field_id,.frame=field,.style=RF_CUSTOM,.title=title});
  RFUIContext *ui=pass->paint;
  if (ui) {
    const RFTheme *t=ui->theme;
    int x=pass->dx+row.x,mid=row.y+row.h/2;
    rf_round_fill(ui,(SDL_Rect){x,mid-RF_BAR_FACE/2,row.w-60,RF_BAR_FACE},t->plate,RF_BAR_RADIUS,0);
    rf_icon(ui,RF_ICON_SEARCH,x+15,mid,t->dim);
    rf_text_draw(ui,title,pass->dx+field.x+4,field.y+9,field.w-8,13,1,0,*text ? t->ink : t->dim);
  }
  if (*text) rf_control(pass,(RFControl){.id=clear_id,.title="Clear search",.style=RF_PLAIN_ICON,
    .frame={field.x+field.w,row.y,36,row.h},.icon=RF_ICON_CLOSE});
  rf_button(pass,done_id,(SDL_Rect){row.x+row.w-54,row.y,54,row.h},"Done");
}
#endif
