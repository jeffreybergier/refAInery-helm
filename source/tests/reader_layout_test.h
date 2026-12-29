/* Included by render_loop_test.c, using the same synthetic source as the benchmark. */
static void reader_match_rows(const RFMarkdown *d,const RFMarkdown *eager,int first,int end)
{
  for (int row=first;row<end;row++) {
    int block=document_block(d,row);
    CHECK(block==document_block(eager,row));
    int i=rf_md_first(d,row),j=rf_md_first(eager,row);
    for (;j<eager->count && eager->runs[j].row==row;i++,j++) {
      CHECK(i<d->count && d->runs[i].row==row);
      const RFMarkdownRun *a=d->runs+i,*b=eager->runs+j;
      CHECK(a->block==b->block && a->n==b->n && a->x==b->x && a->w==b->w);
      CHECK(a->face==b->face && a->size==b->size && a->style==b->style && a->strike==b->strike);
      CHECK(a->header==b->header && a->grid==b->grid && a->cell==b->cell && a->rule==b->rule);
      CHECK(!a->n || !memcmp(a->text,b->text,(size_t)a->n));
      CHECK((!a->url && !b->url) || (a->url && b->url && !strcmp(a->url,b->url)));
      if (a->url && a->w) CHECK(rf_md_hit(d,row,a->x)==rf_md_hit(eager,row,b->x));
    }
    CHECK(i==d->count || d->runs[i].row!=row);
  }
}

static void check_reader_layout(App *app)
{
  RFMarkdown eager={0};
  char *body=reader_fixture();
  reader_fixture_store(app,body);
  RFEntry entry={.id="full",.doc_state=RF_DOC_READY};
  RFReader r={.text=sqlite3_mprintf("%s",body)};
  int w=320,h=568;
  CHECK(entry_document(app,&r.doc,&entry,r.text,w,0));
  CHECK(r.doc.count==0); /* Tap parses, without laying out offscreen text. */
  CHECK(rf_markdown(&eager,body,w));
  unsigned serial=r.doc.serial;
  reader_scroll(&r,w,h,0);
  CHECK(r.doc.rows>=22 && r.doc.rows<32 && !r.doc.incomplete);
  CHECK(strstr(rf_md_copy(&r.doc,1),"original recordings"));
  reader_scroll(&r,w,h,96);
  int runs=r.doc.count;
  reader_scroll(&r,w,h,-96);
  CHECK(!r.scroll && r.doc.count==runs);
  int max_scroll=eager.rows*RF_MD_LINE+READER_TOP+12-h;
  for (int old=-1;r.scroll!=old;) {
    int first=r.scroll/RF_MD_LINE;
    int end=SDL_min(eager.rows,(r.scroll+h-READER_TOP+RF_MD_LINE-1)/RF_MD_LINE);
    reader_match_rows(&r.doc,&eager,first,end);
    CHECK(r.doc.serial==serial);
    old=r.scroll;
    reader_scroll(&r,w,h,96);
  }
  CHECK(r.scroll==max_scroll && r.doc.rows==eager.rows && r.doc.count==eager.count);
  CHECK(strstr(rf_md_copy(&r.doc,r.doc.nblocks-1),"The lantern was still burning."));
  for (int i=0;i<r.doc.nblocks;i++) {
    CHECK(r.doc.blocks[i].overflow==eager.blocks[i].overflow);
    CHECK(rf_md_pan(&r.doc,i,INT_MAX)==rf_md_pan(&eager,i,INT_MAX));
    CHECK(r.doc.blocks[i].pan==eager.blocks[i].pan);
  }
  reader_scroll(&r,w,h,-390);
  int anchor=r.scroll/RF_MD_LINE,remainder=r.scroll%RF_MD_LINE;
  CHECK(rf_md_reflow(&eager,440,&anchor));
  reader_scroll(&r,440,h,0);
  CHECK(r.scroll==SDL_min(anchor*RF_MD_LINE+remainder,eager.rows*RF_MD_LINE+READER_TOP+12-h));
  reader_match_rows(&r.doc,&eager,r.scroll/RF_MD_LINE,
    SDL_min(eager.rows,(r.scroll+h-READER_TOP+RF_MD_LINE-1)/RF_MD_LINE));
  reader_close(&r);
  rf_markdown_clear(&eager);

  /* Preview uses its display cap, not the whole valid parsed piece. The
   * same rows, full block copy, and an overflow affordance are still present. */
  RFEntry compact={.id="preview",.doc_state=RF_DOC_READY};
  char *cut=strstr(body,"## An incident replay");
  CHECK(cut);
  *cut=0;
  CHECK(rf_markdown(&eager,body,252));
  CHECK(entry_document(app,&r.doc,&compact,"",252,1));
  CHECK(r.doc.rows>4 && r.doc.rows<10 && !r.doc.incomplete);
  reader_match_rows(&r.doc,&eager,0,4);
  CHECK(!strcmp(rf_md_copy(&r.doc,1),rf_md_copy(&eager,1)));
  reader_close(&r);
  rf_markdown_clear(&eager);
  rf_store_close(&app->store);
  free(body);
}

static void check_reader_large_blocks(void)
{
  char code[8192]="```\n",table[8192]="|head|link|\n|---|---|\n";
  for (int i=0;i<1500;i++) strcat(code,"x\n");
  strcat(code,"final long code line ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789\n```");
  for (int i=0;i<180;i++) strcat(table,"|wrap this cell in a narrow column|x|\n");
  strcat(table,"|tail|done|");
  const char *bodies[]={code,table};
  for (int i=0;i<2;i++) {
    RFMarkdown preview={.compact=1},eager={0};
    RFReader r={0};
    const int width=240;
    CHECK(rf_md_piece(&preview,bodies[i],1,0) && rf_md_preview(&preview,width,5));
    CHECK(preview.rows>=5 && preview.rows<=8 && preview.count<40);
    const char *copy=rf_md_copy(&preview,0);
    CHECK(copy && strstr(copy,i ? "tail" : "final long code line"));
    CHECK(rf_markdown(&eager,bodies[i],width));
    reader_match_rows(&preview,&eager,0,5);
    CHECK(rf_md_piece(&r.doc,bodies[i],1,0) && rf_md_start(&r.doc,width));
    reader_scroll(&r,width,568,0);
    CHECK(r.doc.rows<40 && r.doc.flow && r.doc.count<160);
    reader_match_rows(&r.doc,&eager,0,21);
    for (int frame=0;frame<300 && (frame==0 || r.pending_scroll);frame++)
      reader_scroll(&r,width,568,frame ? 0 : INT_MAX);
    CHECK(!r.pending_scroll && !r.doc.flow && r.doc.rows==eager.rows);
    reader_match_rows(&r.doc,&eager,0,eager.rows);
    CHECK(r.doc.blocks[0].overflow==eager.blocks[0].overflow);
    CHECK(rf_md_pan(&r.doc,0,INT_MAX) && r.doc.blocks[0].pan==eager.blocks[0].overflow);
    CHECK(rf_md_pan(&r.doc,0,INT_MIN) && !r.doc.blocks[0].pan);
    reader_scroll(&r,width,568,INT_MIN);
    CHECK(!r.scroll && !r.pending_scroll);
    reader_close(&r);
    rf_markdown_clear(&preview);
    rf_markdown_clear(&eager);
  }
}

static void check_reader_max_document_jump(void)
{
  char *body=malloc(RF_MD_BYTES+1);
  CHECK(body);
  memset(body,'x',RF_MD_BYTES);
  body[RF_MD_BYTES]=0;
  RFReader reader={0};
  CHECK(rf_md_piece(&reader.doc,body,1,0) && rf_md_start(&reader.doc,320));
  free(body);
  reader_scroll(&reader,320,568,INT_MAX);
  CHECK(reader.doc.count>0 && reader.doc.rows<40 && reader.pending_scroll);
  const int columns=reader.doc.runs[0].n;
  CHECK(columns>0);
  for (int frame=0;frame<600 && reader.pending_scroll;frame++)
    reader_scroll(&reader,320,568,0);
  CHECK(!reader.pending_scroll && !reader.doc.flow && !reader.doc.layout_failed);
  CHECK(reader.scroll==reader.doc.rows*RF_MD_LINE+READER_TOP+12-568);
  CHECK(reader.doc.count>0);
  const RFMarkdownRun *last=&reader.doc.runs[reader.doc.count-1];
  int tail=RF_MD_BYTES%columns ? RF_MD_BYTES%columns : columns;
  CHECK(last->n==tail && !strncmp(last->text,"xxxx",SDL_min(tail,4)));
  reader_close(&reader);
}

static void check_reader_resize_pan_limit(void)
{
  enum { NO_WIDER_TAIL, WIDER_TAIL, DRAG_BEFORE_TAIL };
  enum { FIRST_WIDE=54, OLD_WIDTH=320, NEW_WIDTH=340, DRAG=5 };
  for (int scenario=NO_WIDER_TAIL;scenario<=DRAG_BEFORE_TAIL;scenario++) {
    RFMarkdown d={0};
    char code[1024]="```\n";
    for (int i=0;i<FIRST_WIDE;i++) strcat(code,"short\n");
    const char *line="0123456789012345678901234567890123456789012345678901234567890123456789";
    strcat(code,line);
    strcat(code,"\nshort\n");
    if (scenario!=NO_WIDER_TAIL) { strcat(code,line); strcat(code,line); strcat(code,"\n"); }
    strcat(code,"```");
    CHECK(rf_md_piece(&d,code,1,0) && rf_md_start(&d,OLD_WIDTH));
    CHECK(rf_md_extend(&d,FIRST_WIDE+1) && d.flow);
    CHECK(rf_md_pan(&d,0,INT_MAX));
    int requested=d.blocks[0].pan,anchor=0;
    CHECK(requested>NEW_WIDTH-OLD_WIDTH);
    CHECK(rf_md_reflow_reader(&d,NEW_WIDTH,&anchor) && d.rows<FIRST_WIDE);
    CHECK(rf_md_extend(&d,FIRST_WIDE+1) && d.flow);
    /* Only the first wide line is measured. Its right edge must still be
     * hittable; applying the retained request uncapped would overshoot it. */
    int last=rf_md_first(&d,FIRST_WIDE+1)-1;
    CHECK(rf_md_hit(&d,FIRST_WIDE,NEW_WIDTH-40-1)==last);
    int fitted=requested-(NEW_WIDTH-OLD_WIDTH);
    /* A fresh drag starts at the visible pan, not the unavailable offset. */
    if (scenario==DRAG_BEFORE_TAIL) CHECK(rf_md_pan(&d,0,-DRAG));
    CHECK(rf_md_extend(&d,INT_MAX) && !d.flow);
    int expected=scenario==WIDER_TAIL ? requested : fitted-(scenario==DRAG_BEFORE_TAIL ? DRAG : 0);
    CHECK(d.blocks[0].pan==expected);
    CHECK(rf_md_reflow(&d,OLD_WIDTH,NULL) && d.blocks[0].pan==expected);
    rf_markdown_clear(&d);
  }
}

static void check_reader_resize_frontier(void)
{
  char *body=reader_fixture();
  RFReader r={0};
  CHECK(rf_md_piece(&r.doc,body,1,0) && rf_md_start(&r.doc,320));
  reader_scroll(&r,320,568,130);
  reader_scroll(&r,460,568,0);
  CHECK(r.doc.flow && r.doc.rows<60);
  reader_close(&r);

  /* A sync edit preserves the requested position but replaces its geometry.
   * Do not treat the old offset as an already measured prefix. */
  CHECK(rf_md_piece(&r.doc,body,1,0) && rf_md_start(&r.doc,320));
  r.scroll=4000;
  reader_scroll(&r,320,568,0);
  CHECK(r.doc.rows<40 && r.pending_scroll && r.scroll+r.pending_scroll==4000);
  for (int i=0;i<30 && r.pending_scroll;i++) reader_scroll(&r,320,568,0);
  CHECK(!r.pending_scroll && r.scroll==4000);
  reader_close(&r);
  free(body);
}

static void check_reader_scrolled_tap(App *app)
{
  Pane *p=app->pane;
  RFReader *r=&p->reader;
  int width=app->width,height=app->height;
  unsigned frame=app->frame;
  app->width=320; app->height=568;
  char body[1300]="[old link](https://example.invalid/guide)\n\n";
  for (int i=0;i<60;i++) strcat(body,"Next paragraph\n\n");
  r->text=sqlite3_mprintf("%s",body);
  CHECK(r->text && rf_md_piece(&r->doc,body,1,0) && rf_md_start(&r->doc,320));
  rf_ui_begin(&app->ui,app->renderer,app->theme,++app->frame,8);
  reader_draw(app,r,320,568,568);
  int x=22,y=READER_TOP+5;
  int id=hit(app,x,y);
  document_press(app,x,y,id);
  CHECK(document_release(app,x,y,id) && p->tap.serial && p->tap.run>=0);
  CHECK(r->doc.runs[p->tap.run].url);
  reader_scroll(r,320,568,2*RF_MD_LINE);
  rf_ui_begin(&app->ui,app->renderer,app->theme,++app->frame,8);
  reader_draw(app,r,320,568,568);
  CHECK(document_target(app,x,y,id).block!=p->tap.block);
  int before=opened;
  document_tick(app,SDL_GetTicks()+500);
  CHECK(opened==before && !p->tap.serial);
  reader_close(r);
  p->press=(RFDocTap){0};
  app->width=width; app->height=height; app->frame=frame;
  rf_ui_purge(&app->ui);
}

static void check_reader_jump_and_failure(App *app)
{
  /* A long single block, with tab stops, a style boundary inside a
   * grapheme, and a final link. The frontier must stop inside the block. */
  char body[12000],*at=body;
  for (int i=0;i<220;i++)
    at+=sprintf(at,"entry-%03d\t*e*&#x301;lan 👩‍💻  ",i);
  strcpy(at," [last](https://example.invalid/guide)");
  RFReader r={.text=sqlite3_mprintf("%s",body)};
  RFMarkdown eager={0};
  CHECK(rf_md_piece(&r.doc,r.text,1,0) && rf_md_start(&r.doc,320));
  CHECK(rf_markdown(&eager,body,320) && eager.nblocks==1);
  reader_scroll(&r,320,568,INT_MAX);
  CHECK(r.pending_scroll>0 && r.doc.rows<eager.rows && r.doc.nblocks==1);
  for (int i=0;r.pending_scroll && i<100;i++) {
    rf_ui_begin(&app->ui,app->renderer,app->theme,(unsigned)i+1,8);
    int prior=r.scroll;
    reader_draw(app,&r,320,568,568);
    CHECK(r.scroll>prior && (!r.pending_scroll || app->ui.next_frame));
    int end=SDL_min(eager.rows,(r.scroll+568-READER_TOP+RF_MD_LINE-1)/RF_MD_LINE);
    reader_match_rows(&r.doc,&eager,r.scroll/RF_MD_LINE,end);
  }
  CHECK(!r.pending_scroll && r.scroll==eager.rows*RF_MD_LINE+READER_TOP+12-568);
  CHECK(r.doc.runs[r.doc.count-1].url && strstr(rf_md_copy(&r.doc,0),"entry-219"));
  reader_close(&r);
  rf_markdown_clear(&eager);

  /* A late geometry-limit failure must not turn into a false end-of-body. */
  at=body;
  for (int i=0;i<32;i++) at+=sprintf(at,"Section %d\n\n",i);
  *at++='e';
  for (int i=0;i<300;i++) { memcpy(at,"́",2); at+=2; }
  *at=0;
  r.text=sqlite3_mprintf("%s",body);
  CHECK(rf_md_piece(&r.doc,r.text,1,0) && rf_md_start(&r.doc,320));
  reader_scroll(&r,320,568,0);
  CHECK(r.doc.rows && !r.doc.layout_failed);
  for (int i=0;i<40 && !r.doc.layout_failed;i++) reader_scroll(&r,320,568,96);
  CHECK(r.doc.layout_failed && !r.doc.rows && !r.doc.count && !r.pending_scroll && !r.doc.frame);
  reader_close(&r);
  rf_ui_purge(&app->ui);
}
