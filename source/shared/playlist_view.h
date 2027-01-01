#ifndef RF_PLAYLIST_VIEW_H
#define RF_PLAYLIST_VIEW_H

/* Acknowledging a REC failure is local to this profile. A later failure of
 * the same job must be visible again, including on duplicate occurrences. */
static int video_failure_ack(App *app,const RFMediaVideo *video,int save)
{
  if (!rf_video_rec_failure(video)) return 0;
  char key[RF_SMALL_SIZE],value[RF_TITLE_SIZE],stored[RF_TITLE_SIZE];
  snprintf(key,sizeof key,"rec.failure.%.48s",video->rec.key.id);
  int n=snprintf(value,sizeof value,"%s:%" PRId64,video->rec.key.id,video->rec.updated);
  if (n<0 || (size_t)n>=sizeof value) return 0;
  if (save) return rf_store_pref_set(&app->store,key,value)==SQLITE_OK;
  return rf_store_pref_get(&app->store,key,stored,sizeof stored)==SQLITE_OK && !strcmp(value,stored);
}

static void video_prepare(App *app,Pane *p,RFMediaPane *v)
{
  int denied=app->media_status.access==RF_ACCESS_REJECTED;
  int refresh=denied || ((!v->valid || v->revision!=app->media_status.revision) && !p->down);
  /* Transfer progress changes much more frequently than membership. Reuse
   * the count and the indexed position while that catalog is unchanged. */
  if (refresh) { v->revision=app->media_status.revision; v->valid=!denied; }
  if (refresh && (denied || !app->media_worker || !v->loaded || v->catalog_revision!=app->media_status.catalog_revision)) {
    v->loaded=v->empty_playlist=0;
    media_object_heading(p,NULL);
    v->catalog_revision=app->media_status.catalog_revision;
    p->count=0;
    RFMediaResult result=denied ? RF_MEDIA_DENIED : v->resolved;
    if (!denied && !app->media_store) {
      v->empty_message=media_catalog_message(app);
      return;
    }
    if (result==RF_MEDIA_OK || result==RF_MEDIA_OFFLINE) {
      int total=0;
      result=rf_media_store_video_count(app->media_store,&v->key,&total);
      if (result==RF_MEDIA_OK) {
        RFMediaRow playlist;
        result=rf_media_store_get(app->media_store,RF_MEDIA_PLAYLISTS,&v->key,&playlist);
        if (result==RF_MEDIA_OK) {
          media_object_heading(p,&playlist);
          v->empty_playlist=!total && playlist.refresh==RF_MEDIA_REFRESH_CURRENT;
        }
      }
      if (result==RF_MEDIA_OK) p->count=total;
    }
    v->empty_message=p->count ? NULL : result==RF_MEDIA_PENDING ? "Loading playlist…" : result!=RF_MEDIA_OK ? media_error(result) :
      v->empty_playlist ? "No Content" : "No confirmed entries";
  }
  RFRange visible=rf_list_range(&p->lv,list_height(app),pane_row_height(p),(size_t)p->count);
  if (visible.first>=visible.end) return;
  if (refresh || (int)visible.first<v->first || (int)visible.end>v->first+v->loaded) {
    int capacity=(int)SDL_arraysize(v->videos);
    int margin=SDL_max(0,(capacity-(int)(visible.end-visible.first))/2);
    int first=SDL_max(0,(int)visible.first-margin), skip=first;
    RFMediaCursor anchor={0};
    if (v->loaded && first>=v->first) {
      anchor.key=v->videos[0].occurrence;
      anchor.ordinal=v->videos[0].ordinal;
      skip-=v->first;
    }
    v->first=first;
    RFMediaResult result=rf_media_store_video_window(app->media_store,&v->key,anchor.key.id[0] ? &anchor : NULL,
      skip,v->videos,capacity,&v->loaded);
    if (result!=RF_MEDIA_OK) { v->valid=0; p->notice=media_error(result); return; }
    for (int i=0;i<v->loaded;i++) v->videos[i].dismissed=video_failure_ack(app,&v->videos[i],0);
  }
  for (int i=(int)visible.first-v->first;i<v->loaded && i+v->first<(int)visible.end;i++)
    media_art_request(app,&v->videos[i].label.artwork);
  /* Stay inside the mounted keyset window. Neither prediction may fetch. */
  for (int distance=0;distance<3;++distance) {
    int next=(int)visible.end-v->first+distance,prior=(int)visible.first-v->first-distance-1;
    if (next>=0 && next<v->loaded) media_art_queue(app,&v->videos[next].label.artwork,1);
    if (prior>=0 && prior<v->loaded) media_art_queue(app,&v->videos[prior].label.artwork,1);
  }
}

/* Prefer a word break for spaced titles. Leave unbroken scripts and long
 * words to the text backend's grapheme-aware wrapping. */
static int video_title_break(const char *title,int width)
{
  if (!strchr(title,' ') || rf_text_measure(title,15,1)<=width) return 0;
  char prefix[RF_MEDIA_TEXT_CAP];
  int last=0;
  for (const char *s=strchr(title,' ');s;s=strchr(s+1,' ')) {
    size_t n=(size_t)(s-title);
    memcpy(prefix,title,n);
    prefix[n]=0;
    if (rf_text_measure(prefix,15,1)>width-2) break;
    last=(int)n;
  }
  return last;
}

static void video_draw(App *app,RFMediaPane *v,int row,SDL_Rect b,RFState state)
{
  int slot=row-v->first;
  if (slot<0 || slot>=v->loaded) return;
  const RFMediaVideo *video=&v->videos[slot];
  const RFTheme *t=app->theme;
  RFUIContext *ui=&app->ui;
  int mid=b.y+b.h/2, right=b.x+b.w-24;
  rf_fill(app->renderer,b,state==RF_STATE_NORMAL ? t->soot : state==RF_STATE_PRESSED ? t->edge : t->plate);
  SDL_Rect thumb={b.x+12,mid-27,SDL_min(96,b.w/4),54};
  rf_round_fill(ui,thumb,t->plate,5,0);
  SDL_Texture *image=NULL;
  for (size_t i=0;i<SDL_arraysize(app->media_art);i++) {
    if (app->media_art[i].texture && rf_media_ui_key_equal(&video->label.artwork,&app->media_art[i].key)) {
      image=app->media_art[i].texture;
      break;
    }
  }
  int w,h;
  if (image && SDL_QueryTexture(image,NULL,NULL,&w,&h)==0 && w>0 && h>0) {
    double scale=fmin((double)thumb.w/w,(double)thumb.h/h);
    int tw=(int)(w*scale),th=(int)(h*scale);
    SDL_Rect dst={thumb.x+(thumb.w-tw)/2,mid-th/2,tw,th};
#ifdef RF_BENCH_ARTWORK
    bench_art_draw(ART_PLAYLIST,SDL_RenderCopy(app->renderer,image,NULL,&dst)==0);
#else
    SDL_RenderCopy(app->renderer,image,NULL,&dst);
#endif
  } else {
#ifdef RF_BENCH_ARTWORK
    bench_art_draw(ART_PLAYLIST,0);
#endif
    rf_icon(ui,RF_ICON_PLAY,thumb.x+thumb.w/2,mid,t->dim);
  }
  int left=thumb.x+thumb.w+10, width=right-20-left;
  rf_fill(app->renderer,(SDL_Rect){left,b.y,b.x+b.w-left,1},t->edge);
  if (width>0) {
    const char *title=*video->label.title ? video->label.title : "Untitled video";
    /* The window can slide or refresh for progress without changing this
     * row's title. Verify the text before reusing layout at this position. */
    int layout_slot=row%VIDEO_WINDOW;
    if (v->titles[layout_slot].width!=width || strcmp(v->titles[layout_slot].text,title)) {
      strcpy(v->titles[layout_slot].text,title);
      v->titles[layout_slot].width=width;
      v->titles[layout_slot].split=video_title_break(title,width);
    }
    int split=v->titles[layout_slot].split;
    if (split) {
      char first[RF_MEDIA_TEXT_CAP];
      memcpy(first,title,(size_t)split);
      first[split]=0;
      rf_text_draw(ui,first,left,mid-33,width,15,1,1,t->ink);
      rf_text_draw(ui,title+split+1,left,mid-13,width,15,1,1,t->ink);
    } else rf_text_draw(ui,title,left,mid-33,width,15,2,1,t->ink);
    int duration_width=0;
    if (video->duration_ms>0) {
      char duration[32];
      media_time(duration,sizeof duration,video->duration_ms);
      duration_width=SDL_min(width,(int)strlen(duration)*8+8);
      rf_right_label(ui,(SDL_Rect){left+width-duration_width,mid+12,duration_width,20},duration,12,t->dim);
    }
    if (width>duration_width+8)
      rf_text_draw(ui,video->label.channel,left,mid+14,width-duration_width-6,13,1,0,t->dim);
  }
  switch (rf_video_state(video)) {
    case VIDEO_PLAYABLE: break;
    case VIDEO_MISSING: rf_icon(ui,RF_ICON_CLOUD_ARROW_DOWN,right,mid,t->brass); break;
    case VIDEO_FAILED:
      rf_icon(ui,RF_ICON_WARNING,right,mid,t==&rf_cleanroom ? (SDL_Color){204,145,0,255} : (SDL_Color){255,209,63,255});
      break;
    case VIDEO_ACTIVE: {
      double progress=rf_video_progress(video);
      if (progress<0) app->video_spinner=1;
      rf_progress_circle(ui,right,mid,13,progress,SDL_GetTicks());
      break;
    }
  }
}

static void video_activate(App *app,Pane *p,RFMediaPane *v,int index)
{
  int slot=index-v->first;
  if (slot<0 || slot>=v->loaded || app->media_status.access==RF_ACCESS_REJECTED) return;
  if (!media_local_ready(app)) { media_notice(app,"Checking local files"); return; }
  const RFMediaVideo *video=&v->videos[slot];
  if (video->playable) {
    media_play(app,v,(RFMediaLine){.kind=MV_QUEUE},&video->occurrence);
    return;
  }
  v->target=*video;
  v->target_index=index;
  p->video_dialog=app->dirty=1;
}

static int video_can_cancel(const RFMediaVideo *video)
{ return !!(video->device.actions&RF_MEDIA_ACTION_BIT(RF_MEDIA_DEVICE_CANCEL)); }

static int video_request(const RFMediaVideo *video,RFMediaAccess access,int remove,RFMediaRequest *out)
{
  RFVideoState state=rf_video_state(video);
  if (state==VIDEO_PLAYABLE) return 0;
  const RFVideoJob *local=&video->device;
  if (remove || state==VIDEO_ACTIVE) {
    if (!video_can_cancel(video)) return 0;
    *out=(RFMediaRequest){.action=RF_MEDIA_DEVICE_CANCEL,.key=local->key};
    return 1;
  }
  int retry_rec=rf_video_rec_failure(video) || (!video->on_rec && video->rec.state==RF_MEDIA_JOB_CANCELLED);
  if (local->state==RF_MEDIA_JOB_FAILED && !retry_rec && (local->actions&RF_MEDIA_ACTION_BIT(RF_MEDIA_DEVICE_RETRY)) &&
      local->error!=RF_MEDIA_STALE && local->error!=RF_MEDIA_MISSING) {
    *out=(RFMediaRequest){.action=RF_MEDIA_DEVICE_RETRY,.key=local->key};
    return 1;
  }
  if (!rf_media_accepts(access,RF_MEDIA_DEVICE_DOWNLOAD)) return 0;
  *out=(RFMediaRequest){.action=RF_MEDIA_DEVICE_DOWNLOAD,.key=video->label.item};
  if (retry_rec) {
    if (!(video->rec.actions&RF_MEDIA_ACTION_BIT(RF_MEDIA_REC_RETRY))) return 0;
    strcpy(out->retry_rec,video->rec.key.id);
  } else if (!(video->actions&RF_MEDIA_ACTION_BIT(RF_MEDIA_DEVICE_DOWNLOAD)) &&
      !(video->rec.actions&RF_MEDIA_ACTION_BIT(RF_MEDIA_REC_CANCEL))) return 0;
  if (local->state==RF_MEDIA_JOB_FAILED) {
    if (!video_can_cancel(video) || strlen(local->key.id)!=36) return 0;
    strcpy(out->replace_device,local->key.id);
  }
  return 1;
}

static void video_dialog_action(App *app,int id)
{
  Pane *p=app->pane;
  RFMediaPane *v=p->media;
  p->video_dialog=0;
  app->dirty=1;
  if (!v || (id!=ELEM_VIDEO_CONFIRM && id!=ELEM_VIDEO_DELETE)) return;
  if (app->media_ticket) { media_notice(app,"Waiting for media command acceptance"); return; }
  RFMediaVideo fresh;
  int loaded=0;
  RFMediaAccess access=app->media_worker ? rf_media_worker_status(app->media_worker).access : app->media_status.access;
  const RFMediaVideo *old=&v->target;
  v->valid=0;
  if (access==RF_ACCESS_REJECTED || !media_local_ready(app) ||
      rf_media_store_video_window(app->media_store,&v->key,NULL,v->target_index,&fresh,1,&loaded)!=RF_MEDIA_OK || !loaded ||
      !rf_media_ui_key_equal(&fresh.occurrence,&old->occurrence) || !rf_media_ui_key_equal(&fresh.label.item,&old->label.item) ||
      !rf_media_ui_key_equal(&fresh.device.key,&old->device.key) || !rf_media_ui_key_equal(&fresh.rec.key,&old->rec.key)) {
    media_notice(app,"Playlist or download changed. Select the video again."); return;
  }
  fresh.dismissed=video_failure_ack(app,&fresh,0);
  RFVideoState state=rf_video_state(&fresh);
  int remove=id==ELEM_VIDEO_DELETE;
  if (state!=rf_video_state(old) || (remove && state!=VIDEO_FAILED) ||
      (state==VIDEO_FAILED && fresh.rec.updated!=old->rec.updated)) {
    media_notice(app,"Download changed. Select the video again."); return;
  }
  if (remove && rf_video_rec_failure(&fresh) && fresh.device.state!=RF_MEDIA_JOB_FAILED) {
    if (!video_failure_ack(app,&fresh,1)) media_notice(app,"Could not clear download error");
    return;
  }
  RFMediaRequest request;
  if (!app->media_worker || app->media_closing || !video_request(&fresh,access,remove,&request)) {
    media_notice(app,"Download action unavailable"); return;
  }
  uint64_t ticket=0;
  RFMediaResult result=rf_media_worker_post(app->media_worker,&request,&ticket);
  if (result==RF_MEDIA_PENDING && ticket) {
    app->media_ticket=app->video_ticket=ticket;
    if (remove && rf_video_rec_failure(&fresh)) (void)video_failure_ack(app,&fresh,1);
  } else if (result!=RF_MEDIA_OK) media_notice(app,media_error(result));
}
#endif
