#ifndef RF_REC_PODCAST_PLAY_H
#define RF_REC_PODCAST_PLAY_H
/* Included by media_view.h: UI handoff from the playlist loader to playback. */
// @relation(RF-SW-HELM-POD-003, scope=range_start, role=Implementation)
static void podcast_start(App *a,const RFPodLoadResult *load)
{
  const char *id=load->request.id;
  RFMediaResult result=load->status;
  if (result==RF_MEDIA_OK) {
    result=rf_media_session_podcast_list(a->media_session,load->slots,load->count,load->start);
  } else if (result==RF_MEDIA_EMPTY) {
    /* Standalone link or an item since removed from the open playlist. */
    RFMediaEntry entry;
    if (rf_podcast_player_entry(&a->store,id,&entry)!=RF_MEDIA_OK) {
      media_notice(a,"Episode unavailable"); return;
    }
    result=rf_media_session_podcast_start(a->media_session,&entry);
  }
  RFMediaSessionView view;
  rf_media_session_view(a->media_session,&view);
  if (result!=RF_MEDIA_OK && !(view.podcast && view.state==RF_MEDIA_SESSION_FAILED &&
      view.entry && !strcmp(view.entry->label.item.id,id))) {
    media_notice(a,media_error(result)); return;
  }
  sqlite3_snprintf(sizeof a->podcast_scope,a->podcast_scope,"%s",load->request.scope);
  media_invalidate(a);
  player_present(a);
}

static void podcast_request_load(App *a,RFPodLoadRequest request)
{
  RFListLoader *l=a->loader;
  SDL_LockMutex(l->lock);
  pod_load_reset(&l->podcast);
  l->podcast.value.request=request;
  l->podcast.state=POD_LOAD_REQUESTED;
  SDL_CondSignal(l->work);
  SDL_UnlockMutex(l->lock);
  a->podcast_loading=1;
  a->dirty=1;
}

static void podcast_cancel_load(App *a)
{
  if (!a->podcast_loading) return;
  RFListLoader *l=a->loader;
  SDL_LockMutex(l->lock);
  if (l->podcast.state==POD_LOAD_READING) sqlite3_interrupt(l->store.db);
  pod_load_reset(&l->podcast);
  SDL_UnlockMutex(l->lock);
  a->podcast_loading=0;
  a->dirty=1;
}

static void podcast_publish_load(App *a)
{
  if (!a->podcast_loading) return;
  if (a->background || a->player.open || podcast_rejected(a)) {
    podcast_cancel_load(a);
    return;
  }
  RFListLoader *l=a->loader;
  SDL_LockMutex(l->lock);
  if (l->podcast.state!=POD_LOAD_READY) {
    SDL_UnlockMutex(l->lock); return;
  }
  RFPodLoadResult ready=l->podcast.value;
  l->podcast.value.slots=NULL;
  pod_load_reset(&l->podcast);
  SDL_UnlockMutex(l->lock);
  a->podcast_loading=0;
  a->dirty=1;
  int changed=0;
  if (ready.status==RF_MEDIA_OK || ready.status==RF_MEDIA_EMPTY) {
    RFPodPlaylistVersion current;
    if (sqlite3_exec(a->store.db,"BEGIN",NULL,NULL,NULL)!=SQLITE_OK) ready.status=RF_MEDIA_IO;
    else {
      if (!podcast_read_version(&a->store,ready.request.scope,&current)) ready.status=RF_MEDIA_IO;
      else changed=strcmp(current.cursor,ready.version.cursor) || current.local!=ready.version.local;
      if (rf_store_commit(&a->store)!=SQLITE_OK) {
        rf_store_rollback(&a->store);
        ready.status=RF_MEDIA_IO;
        changed=0;
      }
    }
  }
  if (changed) podcast_request_load(a,ready.request);
  else podcast_start(a,&ready);
  free(ready.slots);
}

static void podcast_play(App *a,const char *id,const char *scope)
{
  if (!a->media_session) { media_notice(a,"Podcast playback unavailable"); return; }
  RFMediaSessionView v;
  rf_media_session_view(a->media_session,&v);
  if (v.podcast && v.entry && !strcmp(v.entry->label.item.id,id) && !strcmp(a->podcast_scope,scope)) {
    if (v.state==RF_MEDIA_SESSION_PAUSED || v.state==RF_MEDIA_SESSION_FAILED || v.state==RF_MEDIA_SESSION_COMPLETE)
      media_command(a,(RFMediaCommand){.kind=RF_MEDIA_PLAY});
    media_invalidate(a);
    player_present(a);
    return;
  }
  RFPodLoadResult load={.status=RF_MEDIA_EMPTY};
  sqlite3_snprintf(sizeof load.request.id,load.request.id,"%s",id);
  sqlite3_snprintf(sizeof load.request.scope,load.request.scope,"%s",scope);
  if (*scope && a->loader) {
    podcast_request_load(a,load.request);
    return;
  }
  if (*scope) load.status=podcast_snapshot(&a->store,scope,id,&load.slots,&load.count,&load.start);
  podcast_start(a,&load);
  free(load.slots);
}

// @relation(RF-SW-HELM-POD-003, scope=range_end)
#endif
