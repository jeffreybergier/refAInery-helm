#ifndef RF_PHOTO_ZOOM_H
#define RF_PHOTO_ZOOM_H

/* Translation is relative to the fitted center, not source pixels. A higher
 * resolution texture can replace a thumbnail without changing the view. */
typedef struct {
  SDL_Rect box,fit;
  double scale,x,y;
  SDL_FingerID fingers[2];
  SDL_Point points[2],mouse;
  int count,claimed,drag;
} RFPhotoZoom;

static void photo_clamp(RFPhotoZoom *z)
{
  double dx=fmax(0,(z->fit.w*z->scale-z->box.w)/2);
  double dy=fmax(0,(z->fit.h*z->scale-z->box.h)/2);
  z->x=fmax(-dx,fmin(dx,z->x));
  z->y=fmax(-dy,fmin(dy,z->y));
}

static void photo_transform(RFPhotoZoom *z,double x,double y,double dx,double dy,double factor)
{
  double scale=fmax(1,fmin(16,z->scale*factor));
  double ratio=scale/fmax(1,z->scale);
  z->x+=dx+(x-z->box.x-z->box.w*.5-z->x)*(1-ratio);
  z->y+=dy+(y-z->box.y-z->box.h*.5-z->y)*(1-ratio);
  z->scale=scale;
  photo_clamp(z);
}

static SDL_Rect photo_rect(RFPhotoZoom *z,SDL_Rect box,int w,int h)
{
  z->box=box;
  z->fit=chat_fit(box,w,h);
  if (z->scale<1) z->scale=1;
  photo_clamp(z);
  int dw=(int)(z->scale*z->fit.w),dh=(int)(z->scale*z->fit.h);
  return (SDL_Rect){box.x+(box.w-dw)/2+(int)z->x,box.y+(box.h-dh)/2+(int)z->y,dw,dh};
}
#endif
