/* Included by rec_view_test.c; render the actual Notes toolbar with Pango. */
static unsigned original_label_bakes, original_symbol_bakes;
SDL_Texture *__real_rf_text_bake(SDL_Renderer *,const char *,int,int,int,int,SDL_Color,float,SDL_Rect *);
SDL_Texture *__wrap_rf_text_bake(SDL_Renderer *r,const char *text,int size,int width,
                                int lines,int bold,SDL_Color ink,float scale,SDL_Rect *bounds)
{
  original_label_bakes+=!strcmp(text,"Original");
  original_symbol_bakes+=!strcmp(text,"Original ↗");
  return __real_rf_text_bake(r,text,size,width,lines,bold,ink,scale,bounds);
}

static void original_save(SDL_Surface *surface,SDL_Rect row,int scale,const char *name)
{
  const char *dir=getenv("HELM_ORIGINAL_PROOF");
  if (!dir) return;
  char path[1024];
  int n=snprintf(path,sizeof path,"%s/%s.bmp",dir,name);
  assert(n>0 && (size_t)n<sizeof path);
  row=(SDL_Rect){row.x*scale,row.y*scale,row.w*scale,row.h*scale};
  SDL_Surface *crop=SDL_CreateRGBSurfaceWithFormat(0,row.w,row.h,32,SDL_PIXELFORMAT_ARGB8888);
  assert(crop && !SDL_BlitSurface(surface,&row,crop,NULL) && !SDL_SaveBMP(crop,path));
  SDL_FreeSurface(crop);
}

static void original_paint(App *a,SDL_Surface *surface,const RFTheme *theme,
                           int dx,int pressed,const SDL_Rect *clip)
{
  assert(!SDL_RenderSetClipRect(a->renderer,clip));
  assert(!SDL_SetRenderDrawColor(a->renderer,theme->soot.r,theme->soot.g,theme->soot.b,255));
  assert(!SDL_RenderClear(a->renderer));
  rf_ui_begin(&a->ui,a->renderer,theme,++a->frame,32);
  RFControls pass={.paint=&a->ui,.dx=dx,.pressed=pressed};
  rec_controls(a,&pass);
  SDL_RenderPresent(a->renderer);
  assert(!SDL_RenderReadPixels(a->renderer,NULL,SDL_PIXELFORMAT_ARGB8888,surface->pixels,surface->pitch));
}

static Uint32 original_pixel(SDL_Surface *image,int x,int y)
{
  return ((const Uint32 *)((const Uint8 *)image->pixels+y*image->pitch))[x];
}

static int original_pixel_near(Uint32 a,Uint32 b)
{
  /* SDL's scaled software blitters can round RGB differently when clipped. */
  for (int shift=0;shift<24;shift+=8)
    if (abs((int)((a>>shift)&255)-(int)((b>>shift)&255))>2) return 0;
  return (a>>24)==(b>>24);
}

static void check_original_button(int verify)
{
  enum { width=320,height=120,dx=7 };
  App *a=calloc(1,sizeof *a); assert(a);
  a->pane=a->panes;
  a->pane->module=RF_REC;
  a->pane->workspace=REC_READER;
  a->pane->rec.podcast=1;
  a->height=height;
  const RFTheme *themes[]={&rf_after_hours,&rf_cleanroom};
  const char *palettes[]={"after-hours","cleanroom"};
  unsigned symbol_bakes=original_symbol_bakes, label_bakes=original_label_bakes;
  for (int scale=1;scale<=2;++scale) {
    SDL_Surface *target=SDL_CreateRGBSurfaceWithFormat(0,width*scale,height*scale,32,SDL_PIXELFORMAT_ARGB8888);
    assert(target);
    SDL_Surface *full=SDL_ConvertSurface(target,target->format,0), *part=SDL_ConvertSurface(target,target->format,0);
    assert(full && part);
    a->renderer=SDL_CreateSoftwareRenderer(target); assert(a->renderer);
    assert(!SDL_RenderSetScale(a->renderer,scale,scale));
    for (size_t t=0;t<SDL_arraysize(themes);++t) for (int narrow=0;narrow<=1;++narrow) {
      const RFTheme *theme=themes[t];
      a->width=narrow ? 184 : width;
      SDL_Rect row=toolbar_box(a); row.y-=RF_BAR_STEP;
      SDL_Rect box=rf_bar_slot(row,0,2);
      assert(box.h==44 && box.y==height-96);
      row.x+=dx;
      char name[100];
      for (int state=0;state<3;++state) {
        strcpy(a->pane->rec.url,state==2 ? "" : "https://example.invalid/episode");
        int pressed=state ? ELEM_REC_ORIGINAL : 0;
        /* A disabled button ignores the pressed ID and both hit mechanisms. */
        RFControls hit={.x=box.x+box.w-1,.y=box.y+box.h-1};
        rec_controls(a,&hit);
        assert(hit.result==(state==2 ? 0 : ELEM_REC_ORIGINAL));
        hit=(RFControls){.find_id=ELEM_REC_ORIGINAL}; rec_controls(a,&hit);
        if (state==2) assert(!hit.result);
        else assert(hit.result==ELEM_REC_ORIGINAL && SDL_RectEquals(&hit.frame,&box));
        hit=(RFControls){.x=box.x+box.w,.y=box.y+15}; rec_controls(a,&hit);
        assert(!hit.result);
        original_paint(a,full,theme,dx,pressed,NULL);
        snprintf(name,sizeof name,"%s-%dx-%s-%s",palettes[t],scale,narrow ? "narrow" : "full",
                 state==0 ? "normal" : state==1 ? "pressed" : "disabled");
        original_save(full,row,scale,name);
        /* The 38pt rounded face sits inside a 44pt hit target. */
        Uint32 plate=original_pixel(full,(row.x+3)*scale,(row.y+22)*scale);
        assert(original_pixel(full,row.x*scale,(row.y+3)*scale)!=plate);
        SDL_Color bg=state==1 ? theme->edge : theme->plate;
        SDL_Color ink=state==2 ? theme->dim : theme->brass;
        assert(plate==SDL_MapRGB(full->format,bg.r,bg.g,bg.b));
        int edge=-1,top=box.h*scale,bottom=0;
        int left=(box.x+dx)*scale,right=left+box.w*scale,y0=box.y*scale;
        for (int x=left;x<right;++x) for (int y=11*scale;y<(box.h-11)*scale;++y) {
          if (original_pixel(full,x,y0+y)==plate) continue;
          edge=x; top=SDL_min(top,y); bottom=SDL_max(bottom,y);
        }
        assert(edge>=left && edge<right-6*scale);
        assert(top>=12*scale && bottom<32*scale);
        if (verify) {
          assert(original_symbol_bakes==symbol_bakes && "the Original command must not shape the arrow");
          /* The tip is in the upper right; the diagonal runs down-left.
           * A text-only change, dot or mirrored arrow must not satisfy this. */
          int tip=0,tail=0;
          Uint32 solid=SDL_MapRGB(full->format,ink.r,ink.g,ink.b);
          for (int x=edge-2*scale;x<=edge;++x) for (int y=17*scale;y<22*scale;++y)
            tip+=original_pixel(full,x,y0+y)==solid;
          for (int x=edge-9*scale;x<edge-5*scale;++x) for (int y=22*scale;y<28*scale;++y)
            tail+=original_pixel(full,x,y0+y)==solid;
          assert(tip && tail);
        }
        int cut=(edge+1)/scale-3;
        SDL_Rect clip={row.x,row.y,cut-row.x,row.h}, actual;
        original_paint(a,part,theme,dx,pressed,&clip);
        SDL_RenderGetClipRect(a->renderer,&actual);
        assert(SDL_RectEquals(&clip,&actual));
        Uint32 soot=SDL_MapRGB(part->format,theme->soot.r,theme->soot.g,theme->soot.b);
        if (state==1) {
          snprintf(name,sizeof name,"%s-%dx-%s-pressed-clip",palettes[t],scale,narrow ? "narrow" : "full");
          original_save(part,row,scale,name);
        }
        for (int x=left;x<right;++x) for (int y=y0;y<y0+box.h*scale;++y) {
          Uint32 actual_pixel=original_pixel(part,x,y);
          Uint32 expected=x<cut*scale ? original_pixel(full,x,y) : soot;
          assert(x<cut*scale ? original_pixel_near(actual_pixel,expected) : actual_pixel==soot);
        }
      }
    }
    assert(!SDL_RenderSetClipRect(a->renderer,NULL));
    rf_ui_purge(&a->ui);
    SDL_DestroyRenderer(a->renderer);
    SDL_FreeSurface(part); SDL_FreeSurface(full); SDL_FreeSurface(target);
  }
  if (verify) assert(original_label_bakes>label_bakes);
  free(a);
}
