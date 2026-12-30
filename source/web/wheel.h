#ifndef RF_WEB_WHEEL_H
#define RF_WEB_WHEEL_H

/* SDL2's web callback loses the wheel's modifiers and uses the last mouse
 * motion for its location. Queue the same SDL event with the DOM snapshot,
 * choosing the axis before fractional trackpad deltas become whole ticks. */
static EM_BOOL web_wheel(int type,const EmscriptenWheelEvent *wheel,void *data)
{
  (void)type;
  App *app=data;
  double x=wheel->deltaX,y=-wheel->deltaY;
  int shift=app->multi && wheel->mouse.shiftKey;
  int horizontal=shift || fabs(x)>fabs(y);
  double delta=horizontal && x ? x : y;
  if (!isfinite(delta) || !delta) return EM_TRUE;

  /* Match SDL's pixel, line and page units. Keep sub-tick motion only
   * while scrolling on the same axis in the same direction. */
  static double remainder;
  static int axis;
  if (axis!=horizontal || remainder*delta<0) remainder=0;
  axis=horizontal;
  if (wheel->deltaMode==DOM_DELTA_PAGE) delta*=80;
  else delta/=wheel->deltaMode==DOM_DELTA_LINE ? 3 : 100;
  double ticks;
  remainder=modf(remainder+delta,&ticks);
  if (!ticks) return EM_TRUE;
  /* Leave headroom for pixel conversion and the current strip offset. */
  int steps=(int)fmax(-INT_MAX/96,fmin(INT_MAX/96,ticks));
  SDL_Event event={.type=SDL_MOUSEWHEEL};
  event.wheel.windowID=SDL_GetWindowID(app->window);
  event.wheel.mouseX=wheel->mouse.targetX;
  event.wheel.mouseY=wheel->mouse.targetY;
  if (horizontal) event.wheel.x=steps;
  else event.wheel.y=steps;
  SDL_PushEvent(&event);
  return EM_TRUE;
}

static void web_wheel_install(App *app)
{
  /* Replace SDL's listener, rather than applying each gesture twice. */
  emscripten_set_wheel_callback("#canvas",NULL,EM_FALSE,NULL);
  if (app) emscripten_set_wheel_callback("#canvas",app,EM_FALSE,web_wheel);
}
#endif
