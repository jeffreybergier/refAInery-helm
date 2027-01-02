#ifndef RF_CELL_H
#define RF_CELL_H

// @relation(RF-SW-HELM-019, scope=range_start, role=Implementation)
/* Borrowed strings for one draw. Only the owner knows what a row opens. */
typedef enum { RF_CELL_STANDARD, RF_CELL_SUBTITLE, RF_CELL_SUMMARY } RFCellStyle;
typedef enum { CELL_NONE, CELL_SYMBOL, CELL_INITIALS, CELL_AGENT, CELL_MARKER, CELL_RASTER } RFCellImage;
typedef enum { CELL_PLAIN, CELL_DISCLOSE, CELL_CHECK } RFCellAccessory;
typedef enum { CELL_DEFAULT, CELL_SIGNAL, CELL_ALERT } RFCellTone;
typedef struct {
  RFCellStyle style;
  RFCellImage image;
  RFIcon icon;
  SDL_Texture *texture; /* Borrowed for this draw only. */
  RFCellAccessory accessory;
  const char *title, *subtitle, *name, *value, *detail;
  RFCellTone subtitle_tone, detail_tone;
  int emphasized, muted_icon, unread, selected, disabled, divider;
  int min_value_width; /* Optional wider summary value, independent of detail. */
} RFCell;

static SDL_Color cell_tone(const RFTheme *t, RFCellTone tone, SDL_Color normal)
{
  return tone==CELL_ALERT ? t->brass : tone==CELL_SIGNAL ? t->signal : normal;
}

static void cell_image(RFUIContext *ui, const RFCell *c, int x, int y, SDL_Color bg)
{
  const RFTheme *t=ui->theme;
  if (c->image==CELL_RASTER) {
    int w=0,h=0;
    if (c->texture && SDL_QueryTexture(c->texture,NULL,NULL,&w,&h)==0 && w>0 && h>0) {
      double scale=40.0/(w>h ? w : h);
      int dw=SDL_max(1,(int)(w*scale)),dh=SDL_max(1,(int)(h*scale));
      SDL_Rect fit={x-dw/2,y-dh/2,dw,dh};
      SDL_RenderCopy(ui->renderer,c->texture,NULL,&fit);
    }
  } else if (c->image==CELL_SYMBOL) {
    rf_icon(ui,c->icon,x,y,c->muted_icon || c->disabled ? t->dim : t->brass);
  } else if (c->image==CELL_AGENT) {
    SDL_Color disc=t==&rf_cleanroom ? (SDL_Color){221,235,255,255} : (SDL_Color){67,46,54,255};
    rf_icon(ui,RF_ICON_DISC,x,y,disc);
    rf_icon(ui,RF_ICON_ROBOT,x,y,t->brass);
  } else if (c->image==CELL_INITIALS) {
    const char *name=c->name && *c->name ? c->name : c->title;
    unsigned hash=0;
    for (const char *s=name; *s; ++s) hash=hash*31+(unsigned char)*s;
    SDL_Color tint=t==&rf_cleanroom ? (SDL_Color){211,237,232,255} : (SDL_Color){38,68,73,255};
    rf_icon(ui,RF_ICON_DISC,x,y,hash%2 ? tint : t->edge);
    char initials[48]="?";
    size_t n=text_cluster(name,strlen(name));
    if (n && n<sizeof initials) {
      memcpy(initials,name,n);
      const char *last=strrchr(name,' ');
      if (n==1 && last && last[1] && (unsigned char)last[1]<128) initials[n++]=last[1];
      initials[n]=0;
    }
    rf_center_label(ui,(SDL_Rect){x-16,y-16,32,32},initials,14,t->ink);
  }
  if (c->unread) {
    if (c->image!=CELL_MARKER) { x+=13; y+=12; }
    rf_icon(ui,RF_ICON_HALO,x,y,bg);
    rf_icon(ui,RF_ICON_DOT,x,y,t->brass);
  }
}

static void rf_cell_draw(RFUIContext *ui, SDL_Rect b, RFCell c, RFState state)
{
  const RFTheme *t=ui->theme;
  int mid=b.y+b.h/2, left=b.x+(c.image==CELL_NONE ? 16 : 64), right=b.x+b.w-16;
  if (right<=left) return;
  SDL_Color bg=c.selected ? t->plate : t->soot;
  if (c.unread) bg=t==&rf_cleanroom ? (SDL_Color){224,239,255,255} : (SDL_Color){64,45,57,255};
  if (!c.disabled && state!=RF_STATE_NORMAL) bg=state==RF_STATE_PRESSED || c.unread ? t->edge : t->plate;
  rf_fill(ui->renderer,b,bg);
  if (c.divider) rf_fill(ui->renderer,(SDL_Rect){b.x+16,b.y,b.w-32,2},t->edge);
  else rf_fill(ui->renderer,(SDL_Rect){left,b.y,right-left,1},t->edge);
  if (c.unread) rf_fill(ui->renderer,(SDL_Rect){b.x+9,b.y+2,4,b.h-4},t->brass);
  if (c.selected) rf_fill(ui->renderer,(SDL_Rect){b.x+b.w-4,b.y+2,4,b.h-4},t->brass);
  cell_image(ui,&c,b.x+34,mid,bg);
  if (c.accessory!=CELL_PLAIN) {
    int check=c.accessory==CELL_CHECK;
    rf_icon(ui,check ? RF_ICON_CHECK : RF_ICON_NEXT,right-9,mid,check ? t->brass : t->dim);
    right-=28;
  }
  int two=c.style!=RF_CELL_STANDARD;
  int title_end=right, sub_end=right;
  if (c.style==RF_CELL_SUMMARY) {
    /* Each line can reclaim its own empty metadata column. */
    int column=SDL_min(86,(right-left)/2);
    if (c.value && *c.value) {
      int value_width=SDL_min((right-left)/2,SDL_max(column,c.min_value_width));
      title_end-=value_width+8;
      rf_right_label(ui,(SDL_Rect){right-value_width,mid-22,value_width,20},c.value,12,c.unread ? t->brass : t->dim);
    }
    if (c.detail && *c.detail) {
      sub_end-=column+8;
      rf_right_label(ui,(SDL_Rect){right-column,mid+1,column,20},c.detail,12,cell_tone(t,c.detail_tone,t->dim));
    }
  } else if (c.value && *c.value) {
    int column=SDL_min((right-left)/2,SDL_max(38,10*(int)strlen(c.value)+4));
    rf_right_label(ui,(SDL_Rect){right-column,b.y,column,b.h},c.value,13,t->dim);
    title_end=sub_end=right-column-8;
  }
  rf_text_draw(ui,c.title,left,mid-(two ? 23 : 11),title_end-left,17,1,c.unread || c.emphasized,
               c.disabled ? t->dim : t->ink);
  if (two && c.subtitle && *c.subtitle)
    rf_text_draw(ui,c.subtitle,left,mid+1,sub_end-left,14,1,0,
                 cell_tone(t,c.subtitle_tone,c.unread ? t->ink : t->dim));
}
// @relation(RF-SW-HELM-019, scope=range_end)
#endif
