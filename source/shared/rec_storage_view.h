/* Storage only reads worker reports. The destructive action retains the
 * report that was actually tapped, not a refreshed byte count. */
static void storage_size(char out[32],uint64_t bytes)
{
  static const char *const unit[]={"B","KB","MB","GB","TB","PB"};
  double size=(double)bytes;
  size_t i=0;
  while (size>=1000 && i+1<SDL_arraysize(unit)) { size/=1000; i++; }
  snprintf(out,32,i && size<10 ? "%.2f %s" : "%.0f %s",size,unit[i]);
}

static void storage_rows(App *a,RFMediaPane *v)
{
  const RFStorageReport *s=&a->media_status.storage;
  v->shown=*s;
  if (v->removing && !s->pending) {
    a->pane->notice=s->result==RF_MEDIA_OK ? "Downloads removed" : media_error(s->result);
    v->removing=0;
  }
  for (int remote=0;remote<=1;remote++) {
    int first=remote ? RF_STORAGE_REC_NEWS : RF_STORAGE_NEWS;
    int ready=remote ? s->remote && a->media_status.access!=RF_ACCESS_REJECTED : s->local && media_local_ready(a);
    char total[32];
    storage_size(total,s->bytes[first]+s->bytes[first+1]+s->bytes[first+2]);
    media_line(v,MV_INFO,0,-1,remote ? "REC SERVER" : "THIS DEVICE",
      ready ? total : s->pending ? "Checking…" : "Unavailable");
    for (int i=0;i<3;++i) {
      int index=first+i;
      char amount[32];
      storage_size(amount,s->bytes[index]);
      int remove=ready && i && s->bytes[index] && !s->pending;
      media_line(v,remove ? MV_PURGE : MV_INFO,index,-1,media_menu[i].title,ready ? amount : "—");
    }
  }
  if (s->result!=RF_MEDIA_OK) media_info(v,s->result==RF_MEDIA_BUSY ? "Media in use" : "Could not remove downloads",
    s->result==RF_MEDIA_STALE ? "Storage changed · Check and retry" : media_error(s->result));
  else media_info(v,"Select Podcasts or YouTube to remove downloads","News stays available offline.");
}

static void storage_confirm(App *a,Pane *p,int category)
{
  RFMediaPane *v=p->media;
  if (!v || !a->media_worker || a->media_closing) return;
  RFMediaSessionView player=player_view(a);
  if (player.entry && player.state!=RF_MEDIA_SESSION_COMPLETE && player.state!=RF_MEDIA_SESSION_FAILED &&
      ((category==RF_STORAGE_VIDEO && !player.podcast) || (category==RF_STORAGE_AUDIO && player.podcast))) {
    media_notice(a,"Media in use · Finish playback first");
    return;
  }
  RFMediaResult result=rf_media_worker_storage(a->media_worker,(RFStorageCategory)category,&v->confirmed);
  if (result==RF_MEDIA_PENDING) {
    a->media_status=rf_media_worker_status(a->media_worker);
    v->valid=0;
    v->removing=1;
    v->storage_at=SDL_GetTicks()+15000u;
    media_notice(a,"Removing downloads…");
  } else media_notice(a,media_error(result));
}
