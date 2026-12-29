/* Included by render_loop_test.c. Test the pane-local framebuffer, not just
 * the viewport rectangle returned by SDL. */
static void reader_modal_pixels(App *app,SDL_Rect box,Uint32 *pixels,int budget)
{
  SDL_Renderer *r=app->renderer;
  CHECK(!SDL_SetRenderDrawColor(r,253,1,253,255) && !SDL_RenderClear(r));
  CHECK(!SDL_RenderSetViewport(r,&box));
  reader_modal_frame(app,budget);
  CHECK(!SDL_RenderSetViewport(r,NULL));
  CHECK(!SDL_RenderReadPixels(r,&box,SDL_PIXELFORMAT_ARGB8888,pixels,box.w*(int)sizeof *pixels));
}

static void check_reader_modal_frames(App *app)
{
  const SDL_Rect box={16,24,320,568};
  int old_width=app->width,old_height=app->height,old_motion=app->animate_feedback,dirty=app->dirty;
  unsigned frame_id=app->frame;
  app->width=box.w; app->height=box.h; app->animate_feedback=1;
  size_t bytes=(size_t)box.w*box.h*sizeof(Uint32);
  Uint32 *full=malloc(bytes),*frame=malloc(bytes);
  CHECK(full && frame);
  char *body=reader_fixture();
  reader_fixture_store(app,body);
  RFEntry entry={.id="full",.doc_state=RF_DOC_READY};
  Pane *p=app->pane;
  RFReader *r=&p->reader;
  /* Compare every exposed pixel against a settled full-pane paint. */
  r->text=sqlite3_mprintf("%s",body);
  CHECK(r->text && entry_document(app,&r->doc,&entry,r->text,box.w,0));
  reader_modal_pixels(app,box,full,256);
  CHECK(!app->ui.next_frame && r->doc.rows>=22);
  reader_close(r);
  rf_ui_purge(&app->ui);

  r->text=sqlite3_mprintf("%s",body);
  CHECK(r->text && entry_document(app,&r->doc,&entry,r->text,box.w,0));
  unsigned serial=r->doc.serial;
  CHECK(!r->doc.rows && !r->doc.count);
  for (int at=0;at<=RF_PRESENT_MS;at+=17) {
    tick_presentation(app,&p->presentation,PRESENT_TEXT,1000+(Uint32)at);
    int offset=p->presentation.offset,exposed=box.h-offset;
    reader_modal_pixels(app,box,frame,8);
    if (!exposed) {
      CHECK(!r->doc.rows && !r->doc.count && !r->doc.frame);
      CHECK(!app->ui.misses && !app->ui.next_frame);
    }
    int visible_rows=SDL_max(0,exposed-READER_TOP+2+RF_MD_LINE-1)/RF_MD_LINE;
    CHECK(r->doc.rows<=visible_rows+3 && r->doc.serial==serial);
    CHECK(!r->scroll && !r->pending_scroll);
    CHECK(!memcmp(frame+(size_t)offset*box.w,full,(size_t)exposed*box.w*sizeof *frame));
  }
  CHECK(!p->presentation.moving && !p->presentation.offset && !app->ui.next_frame);
  reader_modal_pixels(app,box,frame,8);
  CHECK(!app->ui.misses && !app->ui.next_frame && !memcmp(frame,full,bytes));
  /* Closing does not move the scroll viewport or evict already painted ink.
   * Include the half-open clip edges on either side of a row boundary. */
  const int edges[]={READER_TOP+RF_MD_LINE,READER_TOP+RF_MD_LINE-1,READER_TOP+1,READER_TOP,READER_TOP-1,1,0};
  int rows=r->doc.rows;
  for (size_t i=0;i<SDL_arraysize(edges);i++) {
    int exposed=edges[i],offset=box.h-exposed;
    p->presentation.offset=offset;
    reader_modal_pixels(app,box,frame,8);
    CHECK(r->doc.rows==rows && !r->scroll && !app->ui.misses && !app->ui.next_frame);
    CHECK(!memcmp(frame+(size_t)offset*box.w,full,(size_t)exposed*box.w*sizeof *frame));
  }
  reader_close(r);
  rf_ui_purge(&app->ui);
  /* If frames are skipped, the existing ink budget can require catch-up
   * on arrival. It must settle to the same image and then stop requesting frames. */
  r->text=sqlite3_mprintf("%s",body);
  CHECK(r->text && entry_document(app,&r->doc,&entry,r->text,box.w,0));
  p->presentation=(RFPresentation){0};
  for (int i=0;i<8;i++) {
    reader_modal_pixels(app,box,frame,8);
    if (!app->ui.next_frame) break;
  }
  CHECK(!app->ui.next_frame && !memcmp(frame,full,bytes));
  CHECK(document_target(app,22,READER_TOP+5,0).serial==r->doc.serial);
  reader_close(r);
  rf_ui_purge(&app->ui);
  rf_store_close(&app->store);
  app->width=old_width; app->height=old_height; app->animate_feedback=old_motion;
  app->frame=frame_id; app->dirty=dirty;
  free(body); free(frame); free(full);
}

static void check_reader_modal_scroll(App *app)
{
  int width=app->width,height=app->height,dirty=app->dirty;
  unsigned frame=app->frame;
  app->width=320; app->height=568;
  Pane *p=app->pane;
  RFReader *r=&p->reader;
  RFMailDraft draft={0};
  p->mail.draft=&draft;
  strcpy(p->mail.token,"review");
  char body[2048]="";
  for (int i=0;i<68;i++) strcat(body,"Review line\n");
  r->text=sqlite3_mprintf("%s",body);
  CHECK(r->text);
  p->presentation=(RFPresentation){.kind=PRESENT_TEXT,.moving=1,.offset=480};
  CHECK(reader_height(app)==504);
  reader_modal_frame(app,8);
  CHECK(r->doc.rows>0 && r->doc.rows<8);
  /* Key paging during arrival is still relative to the unshifted review,
   * and the endpoint includes the review footer and bottom padding. */
  layer_key(app,SDLK_PAGEDOWN);
  CHECK(r->scroll+r->pending_scroll==504-96);
  sheet_scroll(app,INT_MAX);
  for (int i=0;i<30 && r->pending_scroll;i++) reader_modal_frame(app,8);
  CHECK(!r->pending_scroll && !r->doc.flow);
  CHECK(r->scroll==r->doc.rows*RF_MD_LINE+READER_TOP+12-504);
  int scroll=r->scroll;
  p->presentation.offset=2;
  reader_modal_frame(app,8);
  CHECK(r->scroll==scroll && !r->pending_scroll);
  CHECK(!document_at(app,22,504));
  p->presentation=(RFPresentation){.kind=PRESENT_TEXT};
  reader_modal_frame(app,8);
  CHECK(r->scroll==scroll && !app->ui.next_frame);
  reader_close(r);

  /* Replacing a scrolled body with a short one can expose part of its
   * first row before the old (row-aligned) scroll would have any ink. */
  app->height=571;
  p->presentation.offset=513;
  r->scroll=240;
  char short_body[256]="";
  for (int i=0;i<19;i++) strcat(short_body,"Review\n");
  strcat(short_body,"Last line");
  r->text=sqlite3_mprintf("%s",short_body);
  CHECK(r->text);
  reader_modal_frame(app,8);
  CHECK(!r->pending_scroll && !r->doc.flow && r->doc.rows==20);
  CHECK(r->scroll==20*RF_MD_LINE+READER_TOP+12-507);
  reader_close(r);
  app->height=568;

  /* A replacement before the next visible paint keeps the requested
   * logical position and extends in slices, not to the replacement's end. */
  char *replacement=reader_fixture();
  RFReader control={0};
  for (int i=0;i<2;i++) {
    RFReader *reader=i ? &control : r;
    reader->text=sqlite3_mprintf("%s",replacement);
    CHECK(reader->text && rf_md_piece(&reader->doc,replacement,1,0) && rf_md_start(&reader->doc,320));
    reader->scroll=4000;
  }
  p->presentation.offset=370;
  app->width=300; /* reflow during animation, after the document changed */
  for (int i=0;i<30;i++) {
    reader_scroll(&control,300,504,0);
    reader_modal_frame(app,8);
    CHECK(r->scroll==control.scroll && r->pending_scroll==control.pending_scroll);
    int first=r->scroll/RF_MD_LINE;
    reader_match_rows(&r->doc,&control.doc,first,SDL_min(r->doc.rows,first+6));
    if (!control.pending_scroll) break;
  }
  CHECK(!r->pending_scroll && r->scroll==4000);
  reader_close(&control);
  reader_close(r);
  free(replacement);
  p->presentation=(RFPresentation){0};
  p->mail.draft=NULL;
  p->mail.token[0]=0;
  rf_ui_purge(&app->ui);
  app->width=width; app->height=height;
  app->frame=frame; app->dirty=dirty;
}
