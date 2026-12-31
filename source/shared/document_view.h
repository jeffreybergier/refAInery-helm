#ifndef RF_DOCUMENT_VIEW_H
#define RF_DOCUMENT_VIEW_H

/* Render and hit-test the very same clipped logical rows in every surface.
 * No rasters or navigation callbacks are kept by the document. */
static int document_block(const RFMarkdown *d,int row)
{
  int lo=0,hi=d->laid;
  while (lo<hi) {
    int m=(lo+hi)/2;
    if (d->blocks[m].bottom<=row) lo=m+1;
    else hi=m;
  }
  return lo<d->laid && row>=d->blocks[lo].row ? lo : -1;
}

/* Keep generated markers out of text shaping, copy and hit testing. */
static void document_task_marker(RFUIContext *ui,int right,int center,RFMarkdownTask task,SDL_Color ink)
{
  enum { side=RF_MD_TASK_SIDE };
  RFIcon icon=task==RF_MD_TASK_DONE ? RF_ICON_TASK_DONE : RF_ICON_TASK;
  rf_icon(ui,icon,right-side/2,center,ink);
#ifdef RF_SYSTEM_TEST
  /* The browser probe reports visible glyphs and their tap targets, not just textures. */
  extern void rf_observe_text(const char *text,SDL_Rect box,int size,int pixels);
  if (ui->icons[icon]) rf_observe_text(task==RF_MD_TASK_DONE ? "☑" : "☐",
    (SDL_Rect){right-side,center-side/2,side,side},side,(int)(side*ui->scale+0.5f));
#endif
}

enum { DOCUMENT_ROW_BLEED=2 };
static void document_row(App *a,RFMarkdown *d,int row,int x,int y,int width,
                         const char *room,const char *event)
{
  int index=document_block(d,row);
  if (index<0) return;
  d->frame=a->frame;
  d->box=(SDL_Rect){x,y-row*RF_MD_LINE,width,d->rows*RF_MD_LINE};
  SDL_Rect old,clip,band={x,y-DOCUMENT_ROW_BLEED,width,RF_MD_LINE+2*DOCUMENT_ROW_BLEED};
  SDL_RenderGetClipRect(a->renderer,&old);
  int clipped=old.w>0 && old.h>0;
  if (clipped && !SDL_IntersectRect(&band,&old,&clip)) return;
  const SDL_Rect *paint=clipped ? &clip : &band;
  SDL_RenderSetClipRect(a->renderer,paint);
  const RFBlock *b=d->blocks+index;
  const RFTheme *t=a->theme;
  int pan=rf_md_visible_pan(b),left=x-pan;
  if (b->rule) rf_fill(a->renderer,(SDL_Rect){x,y+11,width,1},t->edge);
  if (b->code) rf_fill(a->renderer,(SDL_Rect){x,y,width,RF_MD_LINE},t->dark);
  if (b->cols) {
    int start=left+SDL_min(width/3,b->quote*9+b->level*24);
    for (int j=0;j<=b->cols;j++)
      rf_fill(a->renderer,(SDL_Rect){start+j*b->cell,y,1,RF_MD_LINE},t->edge);
    if (row==b->row) rf_fill(a->renderer,(SDL_Rect){x,y,width,1},t->edge);
  }
  for (int j=0;j<SDL_min(5,b->quote);j++)
    rf_fill(a->renderer,(SDL_Rect){x+6*j,y,2,RF_MD_LINE},t->signal);
  int first=rf_md_first(d,row);
  if (row==b->row && first<d->count) {
    int space=d->runs[first].x-3;
    if (b->task) document_task_marker(&a->ui,x+space,y+RF_MD_LINE/2,b->task,t->brass);
    else if (*b->marker) rf_right_label(&a->ui,(SDL_Rect){x,y,space,RF_MD_LINE},b->marker,14,t->brass);
  }
  /* Unaligned rasters start at at; don't spend the bake budget on text
   * to the right of a sliding pane's clip. Keep left-side overhang. */
  int right=d->reading ? paint->x+paint->w : x+width;
  for (int i=first;i<d->count && d->runs[i].row==row;i++) {
    RFMarkdownRun *r=d->runs+i;
    if (r->grid) {
      rf_fill(a->renderer,(SDL_Rect){x,y+RF_MD_LINE-1,width,1},t->edge);
      continue;
    }
    int at=left+r->x;
    if (at>=right || at+r->w<=x) continue;
    if (r->art && room && event) {
      SDL_Rect box={at,y,21,21};
      if (chat_image(a,room,event,r->art-1,box)<=0 && r->n>0 && r->n<RF_MD_RUN) {
        char alt[RF_MD_RUN];
        memcpy(alt,r->text,(size_t)r->n); alt[r->n]=0;
        rf_label(&a->ui,alt,at,y,21,1,RF_ACCENT);
      }
      continue;
    }
    if (!r->n) continue;
    char line[RF_MD_RUN];
    memcpy(line,r->text,(size_t)r->n); line[r->n]=0;
    SDL_Color ink=r->url ? t->signal : r->header ? t->brass : t->ink;
    if ((r->face&4) && !b->code)
      rf_fill(a->renderer,(SDL_Rect){at,y+1,r->w,21},t->dark);
    rf_text_draw(&a->ui,line,at,y+17-r->size,r->w+6,r->size,1,r->face,ink);
    if (r->strike) rf_fill(a->renderer,(SDL_Rect){at,y+11,r->w,1},ink);
    if (r->url) rf_fill(a->renderer,(SDL_Rect){at,y+20,r->w,1},ink);
  }
  if (b->overflow && !b->partial && row==b->bottom-1) {
    int thumb=width*width/(width+b->overflow);
    int offset=(int)((double)pan*(width-thumb)/b->overflow);
    rf_fill(a->renderer,(SDL_Rect){x+offset,y+22,thumb,2},t->signal);
  }
  SDL_RenderSetClipRect(a->renderer,clipped ? &old : NULL);
}

static void reader_draw(App *a,RFReader *r,int width,int height,int exposed)
{
  if (exposed<height && exposed<=READER_TOP-RF_TEXT_PAD && !r->scroll && !r->pending_scroll) return;
  /* Use a one-row layout margin for the rising edge. Paint only bands
   * that can contribute pixels; their ink can start above the row origin. */
  int paint_bottom=SDL_min(height,exposed+DOCUMENT_ROW_BLEED);
  int layout_bottom=SDL_min(height,paint_bottom+RF_MD_LINE);
  reader_advance(r,width,height,layout_bottom,0);
  if (r->pending_scroll) a->ui.next_frame=1;
  int shift=a->pane->presentation.touch.shift;
  if (!r->doc.rows && exposed>READER_TOP-RF_TEXT_PAD) {
    const char *status=r->doc.serial && !r->doc.layout_failed ? "Empty body" : "Document unavailable";
    rf_label(&a->ui,status,20,READER_TOP-shift,width-40,1,RF_NOTE_MUTED);
  }
  int y=READER_TOP-r->scroll%RF_MD_LINE-shift;
  for (int i=r->scroll/RF_MD_LINE;i<r->doc.rows && y<paint_bottom;i++,y+=RF_MD_LINE)
    document_row(a,&r->doc,i,20,y,width-40,r->source,r->selection);
}

// @relation(RF-SW-HELM-DOC-007, RF-SW-HELM-DOC-011, scope=range_start, role=Implementation)
typedef struct { int index; RFPart slots[64]; } ArtSlots;
static int artwork_slot(const RFPart *part,void *context)
{
  ArtSlots *slots=context;
  if (slots->index>=64) return 1;
  slots->slots[slots->index++]=*part;
  return 0;
}
typedef struct { RFMarkdown *doc; size_t left; int pieces, failed; } FloorDocument;
static int floor_document_piece(void *context,RFDocState state,const char *value)
{
  FloorDocument *d=context;
  int authored=value && state==RF_DOC_READY;
  const char *text=!value ? "[Image]" : authored ? value : document_state(state);
  size_t len=strlen(text);
  if (len>d->left || !rf_md_piece(d->doc,text,authored,0)) { d->failed=1; return 0; }
  d->left-=len;
  ++d->pieces;
  return 1;
}

static int floor_window_piece(void *context,size_t row,RFDocState state,const char *value)
{
  FloorDocument *build=context;
  return floor_document_piece(build+row,state,value);
}

typedef struct { RFMarkdown *doc; const ArtSlots *art; size_t left; int index; } MessDocument;
static int mess_document_piece(void *context,RFDocState state,const char *value)
{
  MessDocument *d=context;
  int index=d->index++,slot=0;
  char alt[RF_MD_RUN]="[Image]";
  int emoji=index<d->art->index && d->art->slots[index].kind=='e';
  if (emoji) {
    RFPart part=d->art->slots[index];
    if (part.len && part.len<sizeof alt) {
      memcpy(alt,part.data,part.len); alt[part.len]=0;
    }
    if (!value && state==RF_DOC_READY && part.avail) slot=index+1;
  }
  const char *text=emoji || !value ? alt : state==RF_DOC_READY ? value : document_state(state);
  size_t len=strlen(text);
  if (len>d->left || !rf_md_chat_piece(d->doc,text,!emoji && value && state==RF_DOC_READY,slot)) return 0;
  d->left-=len;
  return 1;
}

static int entry_document_finish(RFMarkdown *d,const RFEntry *e,const char *body,int width,
                                  int floor,int pieces,int ok)
{
  int compact=d->compact,limit=compact ? RF_FLOOR_PREVIEW_BYTES : RF_MD_BYTES;
  if (ok && !pieces) {
    int stale=e->doc_state==RF_DOC_STALE;
    const char *text=stale || e->doc_state==RF_DOC_READY ? body : document_state(e->doc_state);
    if (!text || !*text) text="Empty body";
    ok=(!floor || stale) && strlen(text)<=(size_t)limit &&
       rf_md_piece(d,text,e->doc_state==RF_DOC_READY,0);
  }
  d->has_pieces=pieces>0;
  /* The compact view paints 4 FLOOR / 8 MESS rows. One more preserves
   * its overflow affordance, without needing the tail's run geometry. */
  if (ok && pieces<1024 && (compact ? rf_md_preview(d,width,floor ? 5 : 9) : rf_md_start(d,width)))
    return 1;
  rf_markdown_clear(d);
  const char *fallback=compact ? (*e->preview ? e->preview : "Open full document") : "Document unavailable";
  /* A large authorized first piece is already bounded in the page. Show its
   * opening paragraph as inert text, not an empty card or a parsed fragment
   * with a potentially truncated link. Copy still requires the full reader. */
  char lead[RF_TITLE_SIZE];
  if (floor && compact && e->doc_state==RF_DOC_READY && !e->redacted && *e->text) {
    const char *src=e->text;
    size_t hashes=strspn(src,"#");
    if (hashes && hashes<=6 && src[hashes]==' ') src+=hashes+1;
    size_t len=SDL_min(sizeof lead-1,strcspn(src,"\r\n"));
    while (len && ((unsigned char)src[len]&0xc0)==0x80) --len;
    if (len) { memcpy(lead,src,len); lead[len]=0; fallback=lead; }
  }
  if (!rf_md_literal(d,fallback,width)) return 0;
  d->incomplete=1;
  return 1;
}
/* Use only the authorized piece sequence, or the total body if there are
 * no pieces. Never concatenate Markdown across independent parser contexts. */
// @relation(RF-SW-DOC-001, scope=range_start, role=Implementation)
static int entry_document_at(App *a,RFMarkdown *d,const RFEntry *e,const char *body,
                             const char *thread,const char *id,int width,int compact)
{
  Pane *p=a->pane;
  int floor=p->module==RF_FLOOR;
  int limit=compact ? RF_FLOOR_PREVIEW_BYTES : RF_MD_BYTES;
  d->compact=compact;
  int pieces=0,ok=1;
  if (e->doc_state!=RF_DOC_STALE && floor) {
    FloorDocument build={.doc=d,.left=(size_t)limit};
    ok=rf_doc_floor_pieces(&a->store,thread,id,floor_document_piece,&build,&pieces);
  } else if (e->doc_state!=RF_DOC_STALE && p->module==RF_MESS) {
    ArtSlots art={0};
    if (*e->parts && rf_parts_walk(e->parts,artwork_slot,&art)) art.index=0;
    MessDocument build={d,&art,(size_t)limit,0};
    ok=rf_doc_mess_pieces(&a->store,thread,id,mess_document_piece,&build,&pieces);
  }
  return entry_document_finish(d,e,body,width,floor,pieces,ok);
}
// @relation(RF-SW-DOC-001, scope=range_end)
static int entry_document(App *a,RFMarkdown *d,const RFEntry *e,const char *body,
                          int width,int compact)
{
  Pane *p=a->pane;
  const char *slash=p->module==RF_FLOOR && *e->origin ? strchr(e->id,'/') : NULL;
  return entry_document_at(a,d,e,body,slash ? e->origin : p->thread,slash ? slash+1 : e->id,width,compact);
}

static void document_carry_reader_taps(Pane *p,unsigned serial)
{
  RFMarkdown *doc=&p->reader.doc;
  RFDocTap *gesture[]={&p->press,&p->tap};
  for (size_t i=0;i<SDL_arraysize(gesture);i++) {
    RFDocTap *g=gesture[i];
    if (g->serial==doc->serial &&
        (g->run<0 || (g->run<doc->count && !doc->runs[g->run].url)))
      g->serial=serial;
  }
}

/* The modal owns its layout but not its authority. An edit, redaction or
 * tier change can invalidate it even when the row is no longer visible.
 * Return whether the exact FLOOR layout survived a fresh authority check. */
static int document_revalidate(App *a)
{
  Pane *p=a->pane;
  RFReader *r=&p->reader;
  if (!r->text || !*r->selection) return 0;
  int floor=p->module==RF_FLOOR, retained=0;
  RFStoreVersion version=floor ? rf_store_floor_version(&a->store) : (RFStoreVersion){0};
  RFEntry item={0};
  int found=0;
  char *body=rf_store_reader_body(&a->store,p->module,r->source,p->view_root,r->selection);
  int valid=body!=NULL;
  if (*p->view_root) {
    /* Thread replies live outside the main entries table. */
    valid=valid && !strcmp(body,r->text);
  } else {
    valid=rf_store_entry_get(&a->store,p->module,r->source,r->selection,&found,&item)==SQLITE_OK &&
      found && !item.redacted && !(r->state!=RF_DOC_STALE && item.doc_state==RF_DOC_STALE);
    valid=valid && body!=NULL;
    if (valid && p->module==RF_FLOOR) {
#ifdef RF_NOC_CLIENT
      if (a->networked && rf_noc_tier(&a->store,r->source)!=r->source_tier) valid=0;
#endif
      if (valid && strcmp(p->thread,r->source)) {
        char key[RF_ID_SIZE];
        int n=snprintf(key,sizeof key,"%s/%s",r->source,r->selection);
        valid=group_view(p) && n>=0 && n<(int)sizeof key &&
          rf_group_position(&a->store,&p->timeline,p->thread,key)>=0;
      }
    }
    if (valid && (r->state!=item.doc_state || strcmp(body,r->text) || item.parts[0] ||
                  r->doc.has_pieces || p->module==RF_FLOOR)) {
      RFMarkdown updated={0};
      valid=entry_document_at(a,&updated,&item,body,r->source,r->selection,a->width,0);
      if (valid && r->state==item.doc_state && rf_md_same_source(&r->doc,&updated)) {
        /* Keep the scroll frontier. Only carry non-link gestures into an
         * exact FLOOR layout; a cached link tap never survives revalidation. */
        retained=floor && r->doc.width==updated.width;
        if (retained) document_carry_reader_taps(p,updated.serial);
        r->doc.serial=updated.serial;
        r->doc.frame=0;
        rf_markdown_clear(&updated);
      } else {
        /* Keep the requested scroll for this selection. The replacement
         * resolves and clamps it as its rows are laid out. */
        rf_markdown_clear(&r->doc);
        r->doc=updated;
      }
      r->state=item.doc_state;
      sqlite3_free(r->text);
      r->text=body; body=NULL;
      snprintf(r->quote,sizeof r->quote,"%s",item.reply_to);
    }
  }
  sqlite3_free(body);
  if (floor && !rf_store_same_version(version,rf_store_floor_version(&a->store))) valid=0;
  if (valid) r->version=version;
  else {
    reader_close(r);
    p->notice="Message no longer available";
  }
  return valid && retained;
}
// @relation(RF-SW-HELM-DOC-007, RF-SW-HELM-DOC-011, scope=range_end)

/* A FLOOR snapshot can become stale after advance(), including a frozen
 * outgoing slide. Check the committed version at the presentation boundary,
 * not inside row drawing. Repair once; if another commit raced the repair,
 * do not paint layouts from the now-unproven snapshot. */
static int floor_frame_authority(App *app)
{
  Pane *active=app->pane;
  Ghost *g=&app->ghost;
  int frozen=app->slide && g->view.module==RF_FLOOR && g->view.rows.kind==RF_ROWS_ENTRIES;
  unsigned panes=0;
  for (int i=LIST;i<=app->leaf;++i) {
    Pane *p=&app->panes[i];
    if (!floor_chat(p)) continue;
    int x=pane_x(app,i);
    if (app->multi ? x<app->viewport_w && x+app->width>0 : i==app->leaf) panes|=1u<<i;
  }
  if (!panes && !frozen) return 0;

  RFStoreVersion initial=rf_store_floor_version(&app->store),current=initial;
  int repaired=0;
  for (int i=LIST;i<=app->leaf;++i) if (panes&(1u<<i)) {
    Pane *p=app->pane=&app->panes[i];
    if (!rf_store_same_version(p->chat_version,initial) ||
        (p->reader.version.kind && !rf_store_same_version(p->reader.version,initial))) {
      prepare_rows(app);
      repaired=1;
    }
  }
  if (repaired) current=rf_store_floor_version(&app->store);
  int retry=0;
  for (int i=LIST;i<=app->leaf;++i) if (panes&(1u<<i)) {
    Pane *p=&app->panes[i];
    if (!rf_store_same_version(p->chat_version,current)) {
      chat_clear(p);
      p->win_n=p->win_older=p->reply_open=0;
      p->pending_n=0;
      p->can_queue=p->can_cancel=p->can_wrap=p->cancel_armed=0;
      p->chat_version=(RFStoreVersion){0};
      p->tap=p->press=(RFDocTap){0};
      /* A real race merits another frame; a stable DB error does not. */
      retry=current.kind && !rf_store_same_version(initial,current);
    }
    if (p->reader.version.kind && !rf_store_same_version(p->reader.version,current)) {
      reader_close(&p->reader);
      p->notice="Message no longer available";
    }
  }
  if (frozen && !rf_store_same_version(g->floor_version,current)) {
    g->view.rows=(RFRowSource){0};
    g->view.count=0;
    g->view.pending_n=0;
    g->title[0]=0;
    g->view.empty_message="Transcript changed";
  }
  app->pane=active;
  return retry;
}
#endif
