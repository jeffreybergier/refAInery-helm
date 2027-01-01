/* The first finger at fit uses the usual modal tap/swipe path. The second
 * takes ownership before any release can become a dismissal. */
static int photo_touch(App *a,const SDL_TouchFingerEvent *e)
{
  int x=(int)(e->x*a->viewport_w), y=(int)(e->y*(a->viewport_h-a->viewport_top));
  Pane *p=&a->panes[a->leaf];
  RFPhotoZoom *z=&p->zoom;
  if (app_layer(a) || pane_layer(p)!=PRESENT_PHOTO || p->review_image || p->presentation.moving) return 0;
  SDL_Point point={x-pane_x(a,a->leaf),y};
  if (e->type==SDL_FINGERDOWN) {
    if (!z->count && (pane_at(a,x)!=p || y<NAV_BAR_H || a->finger_active)) return 0;
    if (z->count==2) return 1;
    z->points[z->count]=point;
    z->fingers[z->count++]=e->fingerId;
    if (z->count==2 || z->scale>1) {
      if (a->captured==p) {
        p->presentation.touch=(RFTouch){0};
        p->pressed=ELEM_NONE; p->down=0;
        a->captured=NULL; a->gesture=a->finger_active=0; a->touch_time=0;
      }
      z->claimed=a->dirty=1;
    }
    return z->claimed;
  }
  int i=0;
  while (i<z->count && z->fingers[i]!=e->fingerId) i++;
  if (i==z->count) return z->claimed;
  int claimed=z->claimed;
  SDL_Point old=z->points[i];
  if (claimed && e->type==SDL_FINGERMOTION) {
    if (z->count==2) {
      SDL_Point other=z->points[1-i];
      double before=hypot(old.x-other.x,old.y-other.y),after=hypot(point.x-other.x,point.y-other.y);
      photo_transform(z,(old.x+other.x)*.5,(old.y+other.y)*.5,
        (point.x-old.x)*.5,(point.y-old.y)*.5,before>1 ? after/before : 1);
    } else photo_transform(z,0,0,point.x-old.x,point.y-old.y,1);
    a->dirty=1;
  }
  z->points[i]=point;
  if (e->type==SDL_FINGERUP) {
    --z->count;
    z->fingers[i]=z->fingers[z->count];
    z->points[i]=z->points[z->count];
    if (!z->count) z->claimed=0;
  }
  return claimed;
}

static int photo_mouse(App *a,int event,int x,int y)
{
  Pane *p=&a->panes[a->leaf];
  RFPhotoZoom *z=&p->zoom;
  if (!event && !a->captured && pane_at(a,x)==p && !p->presentation.moving &&
      pane_layer(p)==PRESENT_PHOTO && y>=NAV_BAR_H && z->scale>1) {
    z->mouse=(SDL_Point){x,y}; z->drag=1;
  }
  if (!z->drag) return 0;
  photo_transform(z,0,0,x-z->mouse.x,y-z->mouse.y,1);
  z->mouse=(SDL_Point){x,y};
  if (event==2) z->drag=0;
  a->dirty=1;
  return 1;
}
