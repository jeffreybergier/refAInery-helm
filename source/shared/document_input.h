#ifndef RF_DOCUMENT_INPUT_H
#define RF_DOCUMENT_INPUT_H

// @relation(RF-SW-HELM-DOC-009, RF-SW-HELM-DOC-008, scope=range_start, role=Implementation)
/* A delayed single activation retains no URL, body, row pointer or cache
 * address. Require the very same laid-out document at dispatch. */
enum { DOCUMENT_DOUBLE_MS=320, DOCUMENT_MORE_RUN=-2 };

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
        if (candidate->serial && candidate->frame==app->frame &&
            (document_contains(candidate->box,x,y) || document_contains(candidate->bubble,x,y)))
          return candidate;
      }
    }
  }
  return d && d->serial && d->frame==app->frame && document_contains(d->box,x,y) ? d : NULL;
}

static RFDocTap document_target(App *app,int x,int y,int id)
{
  RFMarkdown *d=document_at(app,x,y);
  if (!d || (id && id<ELEM_ROWS)) return (RFDocTap){0};
  if (app->pane->module==RF_FLOOR && document_contains(d->bubble,x,y))
    return (RFDocTap){d->serial,-1,DOCUMENT_MORE_RUN,x,y,id,SDL_GetTicks()};
  /* Padding belongs to the nearest displayed block, never to a link. */
  int row=SDL_max(0,SDL_min(y-d->box.y,d->box.h-1))/RF_MD_LINE;
  int run=document_contains(d->box,x,y) ? rf_md_hit(d,row,x-d->box.x) : -1;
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

static void copy_plain_text(App *app,const char *text)
{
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

/* A tap can dispatch before the next dirty-frame preparation. A cached
 * FLOOR layout is not authority to export a link or copy its old text. */
static int floor_document_current(App *app,const RFMarkdown *doc)
{
  const Pane *p=app->pane;
  if (p->module!=RF_FLOOR || p->screen!=DETAIL) return 1;
  if (doc==&p->reader.doc && !p->reader.selection[0] && !p->reader.version.kind) return 1;
  RFStoreVersion projected=doc==&p->reader.doc ? p->reader.version : p->chat_version;
  if (rf_store_same_version(projected,rf_store_floor_version(&app->store))) return 1;
  app->dirty=1;
  return 0;
}

static void document_copy(App *app,RFMarkdown *d,int block)
{
#ifdef RF_NOC_CLIENT
  if (app->pane->workspace==REC_READER && d==&app->pane->rec.document &&
      !rec_authorize_document(app,app->pane)) return;
#endif
  if (!floor_document_current(app,d)) {
    Pane *p=app->pane;
    if (d!=&p->reader.doc || !p->reader.selection[0]) return;
    /* Keep the copy within the input event. Only continue if revalidation
     * confirms the open reader still has the same authorized source. */
    if (!document_revalidate(app) || !floor_document_current(app,d)) return;
  }
  const char *text=rf_md_copy(d,block);
  if (text) copy_plain_text(app,text);
  else document_feedback(app,"Expand to copy");
}

static int document_chat_slot(const Pane *p,int id)
{
  if (p->screen!=DETAIL || id<ELEM_ROWS || pane_layer(p)) return -1;
  long slot=p->count-1-(id-ELEM_ROWS)-p->win_first;
  return slot>=0 && slot<p->win_n && !p->win_entries[slot].redacted &&
    p->win_entries[slot].doc_state==RF_DOC_READY ? (int)slot : -1;
}

static int document_same_target(const Pane *p,int old,int id,const RFMarkdown *doc)
{
  if (!*p->tap_event) return id==old;
  /* Backfill can renumber rows even when the painted entry did not move. */
  int slot=document_chat_slot(p,id);
  return slot>=0 && doc==p->documents+slot && !strcmp(p->tap_event,p->win_entries[slot].id) &&
    !strcmp(p->tap_room,p->thread) && !strcmp(p->tap_root,p->view_root) &&
    (p->module!=RF_FLOOR || p->tap_tier==p->tier) && SDL_RectEquals(&p->tap_box,&doc->box);
}

/* A poll can replace the window even before pointer-up. Bind the press
 * to the message now, not just while waiting for a possible second tap. */
static void document_press(App *app,int x,int y,int id)
{
  Pane *p=app->pane;
  p->press=document_target(app,x,y,id);
  if (p->press.serial && p->press.serial==p->tap.serial) return;
  p->tap=(RFDocTap){0};
  p->tap_event[0]=0;
  if (!p->press.serial || (p->module!=RF_MESS && p->module!=RF_FLOOR)) return;
  int slot=document_chat_slot(p,id);
  if (slot>=0 && p->documents[slot].serial==p->press.serial) {
    strcpy(p->tap_room,p->thread);
    strcpy(p->tap_root,p->view_root);
    strcpy(p->tap_event,p->win_entries[slot].id);
    p->tap_box=p->documents[slot].box;
    p->tap_tier=p->tier;
  }
}

static const char *document_link(const RFMarkdown *doc,int run)
{
  return run>=0 && run<doc->count ? doc->runs[run].url : NULL;
}

static int document_release(App *app,int x,int y,int id)
{
  Pane *p=app->pane;
  RFDocTap tap=document_target(app,x,y,id),prev=p->tap;
  p->tap=(RFDocTap){0};
  if (!p->press.serial) return 0;
  if (p->press.serial!=tap.serial || p->press.block!=tap.block) return 1;
  RFMarkdown *d=document_at(app,x,y);
  if (!document_same_target(p,p->press.id,id,d)) return 1;
  if (p->module==RF_FLOOR && p->press.run!=tap.run) {
    /* A retained press is still bound to its link, not just the block.
     * Different runs of a wrapped link have the same target. */
    const char *pressed=document_link(d,p->press.run),*released=document_link(d,tap.run);
    if ((pressed || released) && (!pressed || !released || strcmp(pressed,released))) return 1;
  }
  if (tap.run!=DOCUMENT_MORE_RUN && prev.serial==tap.serial && prev.block==tap.block &&
      tap.when-prev.when<=DOCUMENT_DOUBLE_MS && abs(tap.x-prev.x)<=24 && abs(tap.y-prev.y)<=24) {
    document_copy(app,d,tap.block);
  } else p->tap=tap;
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
  if (!tap.serial || p->down || (tap.run!=DOCUMENT_MORE_RUN && now-tap.when<=DOCUMENT_DOUBLE_MS)) return;
  /* A preserved preview has no hit geometry until the next paint. Wait
   * briefly for that paint, but never replay an old tap on a hidden pane. */
  if (*p->tap_event && !app->background && !app_layer(app) && !pane_layer(p) &&
      now-tap.when<=2*DOCUMENT_DOUBLE_MS) {
    for (int i=0;i<p->win_n;i++) {
      if (p->documents[i].serial==tap.serial && !p->documents[i].frame) {
        app->dirty=1;
        return;
      }
    }
  }
  p->tap=(RFDocTap){0};
  RFMarkdown *d=document_at(app,tap.x,tap.y);
  if (!d || d->serial!=tap.serial || app_layer(app) || app->background) return;
  int id=hit(app,tap.x,tap.y);
  if (!document_same_target(p,tap.id,id,d)) return;
  /* A pinned layout can survive a vertical scroll or horizontal pan. The
   * original run must still be under the pointer, not just in the arena. */
  RFDocTap current=document_target(app,tap.x,tap.y,id);
  if (current.block!=tap.block || current.run!=tap.run || !current.serial) return;
  if (!floor_document_current(app,d)) {
    /* A commit can land just before dispatch. Let a freshly prepared
     * preview prove the same event and gesture; never act on the old one. */
    if (*p->tap_event && now-tap.when<=2*DOCUMENT_DOUBLE_MS) p->tap=tap;
    return;
  }
  const char *url=document_link(d,tap.run);
  if (url) {
#ifdef RF_NOC_CLIENT
    if (p->workspace==REC_READER && d==&p->rec.document && !rec_authorize_document(app,p)) return;
#endif
    open_document_url(app,url);
  } else if (p->screen==DETAIL && id>=ELEM_ROWS && !pane_layer(p)) {
    p->open_body=1;
    activate_control(app,id);
    p->open_body=0;
  }
}
// @relation(RF-SW-HELM-DOC-009, RF-SW-HELM-DOC-008, scope=range_end)
#endif
