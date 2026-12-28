#ifndef RF_DOCUMENT_INPUT_H
#define RF_DOCUMENT_INPUT_H

// @relation(RF-SW-HELM-DOC-009, RF-SW-HELM-DOC-008, scope=range_start, role=Implementation)
/* A delayed single activation retains no URL, body, row pointer or cache
 * address. Require the very same laid-out document at dispatch. */
enum { DOCUMENT_DOUBLE_MS=320 };

static int document_contains(SDL_Rect r,int x,int y)
{
  return x>=r.x && x<r.x+r.w && y>=r.y && y<r.y+r.h;
}

static RFMarkdown *document_at(App *app,int x,int y)
{
  Pane *p=app->pane;
  RFMarkdown *d=NULL;
  if (pane_layer(p)) {
    if (!p->reader.text || y<READER_TOP || y>=reader_height(app)) return NULL;
    d=&p->reader.doc;
  } else if (y>=list_top(app) && y<footer_top(app)) {
    if (p->workspace==MAIL_READ && !p->mail.status) d=p->mail.document.doc;
    else if (p->workspace==REC_READER && p->rec.loaded) d=&p->rec.document;
    else if (p->screen==DETAIL) {
      for (int i=0;i<p->win_n;i++) {
        RFMarkdown *candidate=p->documents+i;
        if (candidate->frame==app->frame && document_contains(candidate->box,x,y)) {
          d=candidate; break;
        }
      }
    }
  }
  return d && d->serial && d->frame==app->frame && document_contains(d->box,x,y) ? d : NULL;
}

static RFDocTap document_target(App *app,int x,int y,int id)
{
  RFMarkdown *d=document_at(app,x,y);
  if (!d || (id && id<ELEM_ROWS)) return (RFDocTap){0};
  int row=(y-d->box.y)/RF_MD_LINE;
  int run=rf_md_hit(d,row,x-d->box.x);
  int block=document_block(d,row);
  if (block<0 || d->blocks[block].rule) return (RFDocTap){0};
  return (RFDocTap){d->serial,block,run,x,y,id,SDL_GetTicks()};
}

static void document_feedback(App *app,const char *message)
{
  app->pane->copy_result=message;
  app->pane->copy_until=SDL_GetTicks()+1600;
  app->dirty=1;
}

static void document_copy(App *app,RFMarkdown *d,int block)
{
  const char *text=rf_md_copy(d,block);
  if (!text) { document_feedback(app,"Expand to copy"); return; }
#ifdef __EMSCRIPTEN__
  static unsigned token;
  int result=document_write(text,++token);
  app->pane->copy_token=result ? 0 : token;
#elif defined(__IPHONEOS__)
  int result=rf_ios_copy(text) ? 1 : -1;
#else
  int result=SDL_SetClipboardText(text)==0 ? 1 : -1;
#endif
  document_feedback(app,!result ? "Copying…" : result>0 ? "Copied" : "Copy failed");
}

static int document_release(App *app,int x,int y,int id)
{
  Pane *p=app->pane;
  RFDocTap tap=document_target(app,x,y,id),prev=p->tap;
  p->tap=(RFDocTap){0};
  if (!p->press.serial) return 0;
  if (p->press.serial!=tap.serial || p->press.block!=tap.block || p->press.id!=id) return 1;
  if (prev.serial==tap.serial && prev.block==tap.block &&
      (!*p->tap_event || SDL_RectEquals(&p->tap_box,&document_at(app,x,y)->box)) &&
      tap.when-prev.when<=DOCUMENT_DOUBLE_MS && abs(tap.x-prev.x)<=24 && abs(tap.y-prev.y)<=24) {
    document_copy(app,document_at(app,x,y),tap.block);
  } else {
    p->tap=tap;
    p->tap_event[0]=0;
    if (p->module==RF_MESS && p->screen==DETAIL && id>=ELEM_ROWS && !pane_layer(p)) {
      long slot=p->count-1-(id-ELEM_ROWS)-p->win_first;
      if (slot>=0 && slot<p->win_n && p->documents[slot].serial==tap.serial &&
          p->win_entries[slot].doc_state==RF_DOC_READY) {
        strcpy(p->tap_room,p->thread);
        strcpy(p->tap_root,p->view_root);
        strcpy(p->tap_event,p->win_entries[slot].id);
        p->tap_box=p->documents[slot].box;
      }
    }
  }
  return 1;
}

static int document_pan(App *app,RFDocTap press,int delta)
{
  if (!press.serial) return 0;
  RFMarkdown *d=document_at(app,press.x,press.y);
  if (!d || d->serial!=press.serial || !rf_md_pan(d,press.block,delta)) return 0;
  app->dirty=1;
  return 1;
}

static void document_tick(App *app,Uint32 now)
{
  Pane *p=app->pane;
#ifdef __EMSCRIPTEN__
  if (p->copy_token) {
    int result=document_poll(p->copy_token);
    if (result) {
      p->copy_token=0;
      document_feedback(app,result>0 ? "Copied" : "Copy failed");
    }
  }
#endif
  if (p->copy_result && SDL_TICKS_PASSED(now,p->copy_until)) {
    p->copy_result=NULL; app->dirty=1;
  }
  RFDocTap tap=p->tap;
  if (!tap.serial || p->down || now-tap.when<=DOCUMENT_DOUBLE_MS) return;
  p->tap=(RFDocTap){0};
  RFMarkdown *d=document_at(app,tap.x,tap.y);
  if (!d || d->serial!=tap.serial || app_layer(app) || app->background ||
      (*p->tap_event && !SDL_RectEquals(&p->tap_box,&d->box)) ||
      tap.id!=hit(app,tap.x,tap.y)) return;
  if (tap.run>=0 && d->runs[tap.run].url) {
    open_document_url(app,d->runs[tap.run].url);
  } else if (p->screen==DETAIL && tap.id>=ELEM_ROWS && !pane_layer(p)) {
    p->open_body=1;
    activate_control(app,tap.id);
    p->open_body=0;
  }
}
// @relation(RF-SW-HELM-DOC-009, RF-SW-HELM-DOC-008, scope=range_end)
#endif
