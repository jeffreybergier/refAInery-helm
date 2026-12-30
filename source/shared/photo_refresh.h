#ifndef HELM_PHOTO_REFRESH_H
#define HELM_PHOTO_REFRESH_H

/* A projection revision can be deferred for scroll stability, but its
 * photo revocations cannot. Validate the bounded set of resident sources
 * on the revision/foreground hooks, before ready uploads or presentation. */
static void photo_refresh(App *app)
{
  if (!app->noc) return;
  enum { FIRST_PANE = MEDIA_CACHE + FAILED_MEDIA_CACHE, SOURCES = FIRST_PANE + LAST_DEPTH + 1 };
  _Static_assert(SOURCES <= 64, "photo validity mask must fit");
  int64_t sources[SOURCES] = {0};
  int tracked = 0;
  for (int i = 0; i < MEDIA_CACHE; ++i) if (app->media_tex[i] && app->media_photo_source[i]) {
    sources[i] = app->media_photo_source[i];
    tracked = 1;
  }
  for (int i = 0; i < FAILED_MEDIA_CACHE; ++i) if (app->failed_media[i][0] && app->failed_photo_source[i]) {
    sources[MEDIA_CACHE+i] = app->failed_photo_source[i];
    tracked = 1;
  }
  for (int i = LIST; i <= app->leaf; ++i) if (app->panes[i].photo[0] && app->panes[i].photo_source) {
    sources[FIRST_PANE+i] = app->panes[i].photo_source;
    tracked = 1;
  }
  uint64_t live = tracked ? rf_asset_photos_live(&app->store, sources, SOURCES) : 0;
  for (int i = 0; i < MEDIA_CACHE; ++i) if (sources[i] && !(live & (UINT64_C(1) << i))) {
    destroy_texture(app->media_tex[i]);
    app->media_tex[i] = NULL;
    app->media_photo_source[i] = 0;
    app->dirty = 1;
  }
  for (int i = 0; i < FAILED_MEDIA_CACHE; ++i) if (sources[MEDIA_CACHE+i] &&
      !(live & (UINT64_C(1) << (MEDIA_CACHE+i)))) {
    app->failed_media[i][0] = 0;
    app->failed_photo_source[i] = 0;
    app->dirty = 1;
  }
  for (int i = LIST; i <= app->leaf; ++i) {
    Pane *p = &app->panes[i];
    if (!p->photo[0]) continue;
    if (p->photo_source ? (live & (UINT64_C(1) << (FIRST_PANE+i))) != 0 :
        rf_asset_photo_allowed(&app->store, p->thread, p->photo)) continue;
    if (app->captured == p) cancel_pointer(app);
    p->photo[0] = 0;
    p->photo_source = 0;
    if (p->presentation.kind == PRESENT_PHOTO) p->presentation = (RFPresentation){0};
    p->notice = "Image no longer available";
    app->dirty = 1;
  }
}
#endif
