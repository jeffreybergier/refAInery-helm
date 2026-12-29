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
    reader_draw(app,&r,320,568);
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
