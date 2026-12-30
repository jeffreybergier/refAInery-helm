/* Included by render_loop_test.c. No font is needed for the cold gutter. */
static void check_task_markers(App *a)
{
  const char *body="1. [x] Checked **☑**\n\n   Second paragraph.\n\n"
    "2. [ ] Open **☐**\n   - [X] Nested [guide](https://example.invalid/guide)\n"
    "3. Numbered\n\n- Bullet\n\nLiteral ☐ ☑\n";
  const RFTheme *themes[]={&rf_after_hours,&rf_cleanroom};
  const char *dir=SDL_getenv("HELM_TASK_MARKER_IMAGES");
  SDL_Renderer *renderer=a->renderer;
  const RFTheme *theme=a->theme;
  int cold_boxes=0;
  for (int width=320;width<=440;width+=120) for (int scale=1;scale<=4;scale++) {
    RFMarkdown d={0};
    CHECK(rf_markdown(&d,body,width) && d.nblocks==6 && d.rows==8);
    CHECK(!strcmp(rf_md_copy(&d,0),"Checked ☑\n\nSecond paragraph."));
    CHECK(!strcmp(rf_md_copy(&d,1),"Open ☐"));
    CHECK(!strcmp(rf_md_copy(&d,2),"Nested guide"));
    CHECK(!strcmp(rf_md_copy(&d,5),"Literal ☐ ☑"));
    CHECK(!strcmp(d.blocks[3].marker,"3.") && !strcmp(d.blocks[4].marker,"•"));
    SDL_Surface *s=SDL_CreateRGBSurface(0,width*scale,(d.rows*RF_MD_LINE+24)*scale,32,
      0x00ff0000,0x0000ff00,0x000000ff,0xff000000);
    CHECK(s);
    a->renderer=SDL_CreateSoftwareRenderer(s);
    CHECK(a->renderer && !SDL_RenderSetScale(a->renderer,scale,scale));
    for (int palette=0;palette<2;palette++) {
      a->theme=themes[palette];
      const SDL_Color bg=a->theme->dark,c=a->theme->brass;
      const Uint32 background=SDL_MapRGBA(s->format,bg.r,bg.g,bg.b,255);
      const Uint32 brass=SDL_MapRGBA(s->format,c.r,c.g,c.b,255);
      rf_ui_begin(&a->ui,a->renderer,a->theme,1,32);
      rf_fill(a->renderer,(SDL_Rect){0,0,width,s->h/scale},bg);
      for (int row=0;row<d.rows;row++)
        document_row(a,&d,row,20,12+row*RF_MD_LINE,width-40,NULL,NULL);
      SDL_RenderPresent(a->renderer);
      if (dir) {
        char file[512];
        int n=snprintf(file,sizeof file,"%s/%d-%dx-%s.bmp",dir,width,scale,
          palette ? "cleanroom" : "after-hours");
        CHECK(n>0 && n<(int)sizeof file && !SDL_SaveBMP(s,file));
      }
      rf_ui_purge(&a->ui);
      rf_ui_begin(&a->ui,a->renderer,a->theme,2,0);
      rf_fill(a->renderer,(SDL_Rect){0,0,width,s->h/scale},bg);
      for (int row=0;row<d.rows;row++)
        document_row(a,&d,row,20,12+row*RF_MD_LINE,width-40,NULL,NULL);
      SDL_RenderPresent(a->renderer);
      CHECK(a->ui.misses==0);
      for (int i=0;i<3;i++) {
        const RFBlock *b=&d.blocks[i];
        int row=b->row,first=rf_md_first(&d,row),indent=i==2 ? 48 : 24;
        CHECK(b->task==(i==1 ? RF_MD_TASK_OPEN : RF_MD_TASK_DONE) && d.runs[first].x==indent);
        CHECK(document_block(&d,row)==i && rf_md_hit(&d,row,indent-8)==-1);
        CHECK(rf_md_hit(&d,row,indent)==first);
        /* Identical square bounds, stroke color, empty vs. checked interior,
         * and no stray ink in the gutter when the text cache is cold. */
        int left=(20+indent-3-10)*scale,top=(12+row*RF_MD_LINE+7)*scale;
        int inner=0,edge=0,outside=0,partial=0,cutout=0;
        for (int y=(12+row*RF_MD_LINE)*scale;y<(12+(row+1)*RF_MD_LINE)*scale;y++) {
          const Uint32 *p=(const Uint32 *)((Uint8 *)s->pixels+y*s->pitch);
          for (int x=0;x<(20+indent)*scale;x++) {
            int dx=x-left,dy=y-top,side=10*scale;
            if (dx<0 || dx>=side || dy<0 || dy>=side) outside+=p[x]!=background;
            else {
              partial+=p[x]!=background && p[x]!=brass;
              if (dx<scale || dx>=side-scale || dy<scale || dy>=side-scale) edge+=p[x]==brass;
              else if (dx>=2*scale && dx<8*scale && dy>=2*scale && dy<8*scale) {
                inner+=p[x]==brass;
                cutout+=p[x]!=brass;
              }
            }
          }
        }
        int ok=!outside && partial && edge>=20*scale*scale && (i==1 ? inner==0 : inner>=5*scale*scale && cutout>=5*scale*scale);
        if (!ok) fprintf(stderr,"task marker: %dpx %dx palette=%d item=%d edge=%d inner=%d outside=%d\n",
          width,scale,palette,i,edge,inner,outside);
        cold_boxes+=ok;
      }
    }
    rf_ui_purge(&a->ui);
    SDL_DestroyRenderer(a->renderer);
    SDL_FreeSurface(s);
    rf_markdown_clear(&d);
  }
  a->renderer=renderer;
  a->theme=theme;
  CHECK(cold_boxes==48);

  /* Keep the old minimum gutter even when the depth-based indent is capped. */
  RFMarkdown narrow={0};
  CHECK(rf_markdown(&narrow,"- [X] X\n- [ ] X",84) && narrow.count==2);
  CHECK(narrow.runs[0].x==17 && narrow.runs[1].x==17);
  rf_markdown_clear(&narrow);
}

static void check_task_marker_copy(App *a)
{
  Pane *p=a->pane;
  RFReader *r=&p->reader;
  int height=a->height;
  a->height=568;
  r->text=sqlite3_mprintf("- [x] [guide](https://example.invalid/guide) ☑");
  CHECK(r->text && rf_md_piece(&r->doc,r->text,1,0) && rf_md_start(&r->doc,320));
  rf_ui_begin(&a->ui,a->renderer,a->theme,a->frame,0);
  reader_draw(a,r,320,a->height,a->height);
  int x=36,y=READER_TOP+12;
  RFDocTap tap=document_target(a,x,y,0);
  CHECK(tap.serial && tap.block==0 && tap.run==-1); /* Box isn't the adjacent link. */
  for (int i=0;i<2;i++) {
    document_press(a,x,y,0);
    CHECK(document_release(a,x,y,0));
  }
  char *clipboard=SDL_GetClipboardText();
  CHECK(clipboard && !strcmp(clipboard,"guide ☑"));
  SDL_free(clipboard);
  p->press=(RFDocTap){0};
  p->copy_result=NULL;
  p->copy_until=0;
  reader_close(r);
  a->height=height;
}
