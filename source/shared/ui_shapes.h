/* Private to ui.c. Keep geometry in points; only the masks are in pixels. */
static SDL_Texture *circle_mask(RFUIContext *ui,int diameter,SDL_Color ink)
{
  if (diameter<1 || diameter>=(int)SDL_arraysize(ui->circles)) return NULL;
  SDL_Texture **slot=&ui->circles[diameter];
  if (!*slot) {
    float scale=SDL_min(ui->scale,4.f);
    /* Even masks must split into four equal source rectangles. */
    int pixels=(diameter&1) ? (int)(diameter*scale+.5f) : 2*(int)(diameter*scale*.5f+.5f);
    *slot=bake_icon(ui->renderer,RF_ICON_DISC,pixels);
    if (!*slot) return NULL;
  }
  SDL_SetTextureColorMod(*slot,ink.r,ink.g,ink.b);
  SDL_SetTextureAlphaMod(*slot,ink.a);
  return *slot;
}

void rf_circle(RFUIContext *ui,int x,int y,int diameter,SDL_Color color)
{
  SDL_Texture *mask=circle_mask(ui,diameter,color);
  SDL_Rect box={x-diameter/2,y-diameter/2,diameter,diameter};
  if (mask) SDL_RenderCopy(ui->renderer,mask,NULL,&box);
}

/* Nonoverlapping slices also work for translucent thumbs. No changes to
 * renderer scale, viewport or clip during nested sheet/list painting. */
void rf_round_fill(RFUIContext *ui,SDL_Rect b,SDL_Color c,int radius,int square_bottom)
{
  if (b.w<=0 || b.h<=0) return;
  int r=SDL_min(radius,SDL_min(b.w/2,b.h/(square_bottom ? 1 : 2)));
  SDL_Texture *mask=circle_mask(ui,2*r,c);
  int pixels;
  if (!mask || SDL_QueryTexture(mask,NULL,NULL,&pixels,NULL)) {
    rf_fill(ui->renderer,b,c);
    return;
  }
  int half=pixels/2,rows=square_bottom ? 1 : 2;
  if (b.h>rows*r) rf_fill(ui->renderer,(SDL_Rect){b.x,b.y+r,b.w,b.h-rows*r},c);
  for (int row=0;row<rows;row++) {
    int y=row ? b.y+b.h-r : b.y;
    if (b.w>2*r) rf_fill(ui->renderer,(SDL_Rect){b.x+r,y,b.w-2*r,r},c);
    for (int col=0;col<2;col++) {
      SDL_Rect src={col*half,row*half,half,half};
      SDL_Rect dst={col ? b.x+b.w-r : b.x,y,r,r};
      SDL_RenderCopy(ui->renderer,mask,&src,&dst);
    }
  }
}

/* The token chart is static while scrolling. Cache one raster, including
 * angular coverage at the slice boundaries and both circular edges. */
void rf_token_ring(RFUIContext *ui,int x,int y,const double ends[4],const SDL_Color colors[5])
{
  enum { diameter=102 };
  if (!ui->donut || memcmp(ends,ui->donut_ends,sizeof ui->donut_ends) ||
      memcmp(colors,ui->donut_colors,sizeof ui->donut_colors)) {
    int side=(int)(diameter*SDL_min(ui->scale,4.f)+.5f);
    SDL_Surface *s=SDL_CreateRGBSurface(0,side,side,32,0xff0000,0xff00,0xff,0xff000000);
    if (!s) return;
    for (int j=0;j<side;j++) {
      Uint32 *row=(Uint32 *)((Uint8 *)s->pixels+j*s->pitch);
      for (int i=0;i<side;i++) {
        double dx=i+.5-side*.5,dy=j+.5-side*.5,d=sqrt(dx*dx+dy*dy);
        if (d<side/3.-1 || d>side*.5+1) { row[i]=0; continue; }
        unsigned r=0,g=0,b=0,n=0;
        for (int k=0;k<4;k++) {
          double u=dx+(k&1 ? .25 : -.25),v=dy+(k&2 ? .25 : -.25);
          double dist=u*u+v*v;
          if (dist<side*side/9. || dist>side*side/4.) continue;
          double angle=atan2(u,-v)/6.283185307179586;
          if (angle<0) angle+=1;
          int slice=0;
          while (slice<4 && angle>=ends[slice]) ++slice;
          SDL_Color c=colors[slice];
          r+=c.r; g+=c.g; b+=c.b; ++n;
        }
        row[i]=n ? ((255*n/4)<<24) | ((r/n)<<16) | ((g/n)<<8) | (b/n) : 0;
      }
    }
    SDL_Texture *texture=SDL_CreateTextureFromSurface(ui->renderer,s);
    SDL_FreeSurface(s);
    if (!texture) return;
    if (ui->donut) SDL_DestroyTexture(ui->donut);
    ui->donut=texture;
    memcpy(ui->donut_ends,ends,sizeof ui->donut_ends);
    memcpy(ui->donut_colors,colors,sizeof ui->donut_colors);
  }
  SDL_Rect box={x-diameter/2,y-diameter/2,diameter,diameter};
  SDL_RenderCopy(ui->renderer,ui->donut,NULL,&box);
}
