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

static void reader_modal_settle(App *app)
{
  for (int frame=0;frame<16;frame++) {
    reader_modal_frame(app,256);
    if (!app->ui.next_frame) return;
  }
  CHECK(!app->ui.next_frame);
}

static void check_reader_sync_page(App *display,int revoke)
{
  App *app=calloc(1,sizeof *app);
  CHECK(app);
  app->width=320; app->height=548;
  app->window=display->window; app->renderer=display->renderer; app->theme=display->theme;
  app->leaf=DETAIL;
  Pane *p=app->pane=&app->panes[DETAIL];
  p->screen=DETAIL; p->module=RF_FLOOR; p->session_detail=1; p->tier=2;
  strcpy(p->thread,"reader-sync");
  char *body=reader_fixture(),path[]="build/reader-sync-XXXXXX";
  int fd=mkstemp(path);
  CHECK(fd>=0 && !close(fd));
  CHECK(rf_store_open(&app->store,path)==SQLITE_OK);
  RFStore writer={0};
  CHECK(sqlite3_open_v2(path,&writer.db,SQLITE_OPEN_READWRITE,NULL)==SQLITE_OK);
  char *sql=sqlite3_mprintf(
    "BEGIN; CREATE TABLE noc_transcripts(id TEXT PRIMARY KEY,tier INTEGER);"
    "INSERT INTO noc_transcripts VALUES('reader-sync',2);"
    "INSERT INTO entries(module,thread,id,time,author,body,card) VALUES"
    "(2,'reader-sync','report',1,'Survey agent','','answer'),"
    "(2,'reader-sync','another',2,'Survey agent','Another report','answer');"
    "INSERT INTO documents VALUES(2,'reader-sync','report','',0,'rf-md-1','desc:2',1,'',%d,%Q,'[]','','');"
    "COMMIT;",(int)strlen(body),body);
  CHECK(sql && !sqlite3_exec(writer.db,sql,NULL,NULL,NULL));
  sqlite3_free(sql);
  free(body);
  refresh_detail(app);
  int settled=0;
  RFReader *r=&p->reader;
  const SDL_Event page={.key={.type=SDL_KEYDOWN,.keysym.sym=SDLK_PAGEDOWN}};
  for (int edit=0;edit<2;edit++) {
    prepare_rows(app);
    long row=reading_position(app,"report");
    CHECK(row>=0);
    activate_control(app,ELEM_ROWS+(int)row);
    CHECK(r->text && !r->doc.rows);
    unsigned serial=r->doc.serial;
    CHECK(input(app,app->window,&page));
    CHECK(r->pending_scroll>0 && r->scroll+r->pending_scroll==452);
    if (edit) {
      CHECK(!sqlite3_exec(writer.db,"BEGIN; UPDATE documents SET "
        "markdown=markdown || char(10,10) || 'Verified amendment', bytes=bytes+length('Verified amendment')+2 "
        "WHERE owner='reader-sync' AND id='report'",NULL,NULL,NULL));
      if (revoke) CHECK(rf_store_entry_meta(&writer,RF_FLOOR,p->thread,"report",0,1,"","","",0,"","")==SQLITE_OK);
      CHECK(!sqlite3_exec(writer.db,"COMMIT",NULL,NULL,NULL));
      prepare_rows(app); /* Observe the commit after the key, before the first paint. */
      if (revoke) {
        CHECK(!r->text && !r->doc.serial && !r->scroll && !r->pending_scroll);
        row=reading_position(app,"another");
        CHECK(row>=0);
        activate_control(app,ELEM_ROWS+(int)row);
        CHECK(r->text && !strcmp(r->selection,"another"));
        reader_modal_frame(app,256);
        CHECK(!r->scroll && !r->pending_scroll);
        reader_close(r);
        break;
      }
      CHECK(r->text && strstr(r->text,"Verified amendment") && r->doc.serial!=serial);
    }
    reader_modal_settle(app);
    if (!edit) settled=r->scroll;
    if (r->scroll!=452) fprintf(stderr,"Page Down (%s): %d px; expected 452 px\n",edit ? "edited" : "control",r->scroll);
    CHECK(!r->pending_scroll && settled==452 && r->scroll==settled);
    if (edit) {
      /* The reader's end request must clamp against the edited length,
       * not the old frontier or the new prefix only. */
      sheet_scroll(app,INT_MAX);
      CHECK(r->pending_scroll>0 && r->scroll+r->pending_scroll==INT_MAX);
      char shorter[768]="# Shortened report\n\n";
      for (int i=0;i<36;i++) strcat(shorter,"Verification note\n\n");
      sql=sqlite3_mprintf("UPDATE documents SET markdown=%Q,bytes=%d WHERE owner='reader-sync' AND id='report'",
                          shorter,(int)strlen(shorter));
      CHECK(sql && !sqlite3_exec(writer.db,sql,NULL,NULL,NULL));
      sqlite3_free(sql);
      prepare_rows(app);
      reader_modal_settle(app);
      CHECK(!r->pending_scroll && !r->doc.flow && r->doc.nblocks==37);
      CHECK(r->scroll==r->doc.rows*RF_MD_LINE+READER_TOP+12-app->height);
    }
    activate_control(app,ELEM_CLOSE_TEXT);
  }
  chat_clear(p);
  rf_ui_purge(&app->ui);
  rf_store_close(&writer);
  rf_store_close(&app->store);
  CHECK(!unlink(path));
  free(app);
}

static void check_reader_modal_pan_resize(App *app)
{
  int width=app->width,height=app->height;
  unsigned frame=app->frame;
  const SDL_Rect box={0,0,340,568};
  app->width=320; app->height=box.h;
  RFReader *r=&app->pane->reader;
  char code[1024]="```\n";
  enum { WIDE_ROW=54, PAN=160 };
  for (int i=0;i<WIDE_ROW;i++) strcat(code,"short\n");
  strcat(code,"012345678901234567890123456789012345\tABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz\n");
  for (int i=0;i<30;i++) strcat(code,"tail\n");
  strcat(code,"```");
  r->text=sqlite3_mprintf("%s",code);
  CHECK(r->text && rf_md_piece(&r->doc,code,1,0) && rf_md_start(&r->doc,320));
  RFMarkdown eager={0};
  CHECK(rf_markdown(&eager,code,320));
  /* Scroll only far enough to see the wide line, not the end of the block. */
  int scroll=(WIDE_ROW-8)*RF_MD_LINE;
  reader_scroll(r,app->width,app->height,scroll);
  for (int i=0;i<16 && r->pending_scroll;i++) reader_scroll(r,app->width,app->height,0);
  CHECK(r->scroll==scroll && r->doc.flow);
  CHECK(rf_md_pan(&r->doc,0,PAN) && rf_md_pan(&eager,0,PAN));
  reader_scroll(r,app->width,app->height,-scroll);
  CHECK(!r->scroll);
  app->width=box.w;
  reader_scroll(r,app->width,app->height,0);
  CHECK(r->doc.flow && r->doc.rows<WIDE_ROW);
  CHECK(rf_md_reflow(&eager,box.w,NULL) && eager.blocks[0].pan==PAN);

  /* Compare the resized lazy block with a fully measured one at the
   * top and again at the wide line, both before reaching the block end. */
  size_t bytes=(size_t)box.w*box.h*sizeof(Uint32);
  Uint32 *actual=malloc(bytes),*expected=malloc(bytes);
  CHECK(actual && expected);
  for (int wide=0;wide<2;wide++) {
    if (wide) {
      reader_scroll(r,app->width,app->height,scroll);
      for (int i=0;i<16 && r->pending_scroll;i++) reader_scroll(r,app->width,app->height,0);
    }
    CHECK(r->scroll==(wide ? scroll : 0) && r->doc.flow);
    RFMarkdown lazy=r->doc;
    r->doc=eager;
    reader_modal_pixels(app,box,expected,256);
    eager=r->doc;
    r->doc=lazy;
    reader_modal_pixels(app,box,actual,256);
    CHECK(!memcmp(actual,expected,bytes));
  }
  int line=rf_md_first(&r->doc,WIDE_ROW);
  int after_tab=line+2;
  CHECK(after_tab<r->doc.count && r->doc.runs[after_tab].row==WIDE_ROW && !r->doc.runs[line+1].n);
  int x=20+r->doc.runs[after_tab].x-PAN+1,y=READER_TOP+8*RF_MD_LINE+5;
  CHECK(x>20 && x<box.w-20);
  int id=hit(app,x,y);
  CHECK(document_target(app,x,y,id).run==after_tab);
  for (int i=0;i<2;i++) {
    document_press(app,x,y,id);
    CHECK(document_release(app,x,y,id));
  }
  char *copy=SDL_GetClipboardText();
  CHECK(copy && !strcmp(copy,rf_md_copy(&eager,0)) && strstr(copy,"ABCDEFGHIJKLMNOPQRSTUVWXYZ"));
  SDL_free(copy);
  app->pane->press=(RFDocTap){0};
  app->pane->copy_result=NULL;
  reader_close(r);
  rf_markdown_clear(&eager);
  rf_ui_purge(&app->ui);
  app->width=width; app->height=height; app->frame=frame;
  free(expected); free(actual);
}
