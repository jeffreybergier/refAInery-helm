/* Worker-only snapshots. A purge must match the exact set displayed before
 * confirmation. Neither a new transfer nor a replacement is swept up. */
RFMediaResult rf_media_worker_storage(RFMediaWorker *w,RFStorageCategory category,const RFStorageReport *confirmed)
{
  if (!w || (category!=RF_STORAGE_REFRESH && category!=RF_STORAGE_AUDIO && category!=RF_STORAGE_VIDEO &&
      category!=RF_STORAGE_REC_AUDIO && category!=RF_STORAGE_REC_VIDEO)) return RF_MEDIA_INVALID;
  SDL_LockMutex(w->mutex);
  RFStorageReport *s=&w->status.storage;
  RFMediaResult r=RF_MEDIA_PENDING;
  if (!active(w) || !w->status.catalog_ready || s->pending) r=RF_MEDIA_BUSY;
  else if (category && (!confirmed || !confirmed->bytes[category] || !*confirmed->basis[category] ||
           strcmp(s->basis[category],confirmed->basis[category]))) r=RF_MEDIA_STALE;
  else {
    w->storage_request=category;
    s->pending=1;
    ++w->status.revision;
    SDL_CondSignal(w->wake);
  }
  SDL_UnlockMutex(w->mutex);
  return r;
}

static int storage_add(RFStorageReport *s,RFStorageCategory category,const char *id,const char *revision,uint64_t bytes)
{
  char key[2*RF_MEDIA_ID_CAP+100];
  int n=snprintf(key,sizeof key,"%s:%s:%s:%" PRIu64,s->basis[category],id,revision,bytes);
  if (n<0 || (size_t)n>=sizeof key || UINT64_MAX-s->bytes[category]<bytes) return 0;
  pod_hash(s->basis[category],(const unsigned char *)key,(size_t)n,0,1);
  s->bytes[category]+=bytes;
  return 1;
}

static int storage_local(Engine *e,RFStorageReport *s)
{
  RFStore *db=&e->lane.db;
  sqlite3_stmt *q=pod_query(db,"SELECT sum(bytes) FROM rec_bodies WHERE ref IN (SELECT i.ref FROM rec_items i "
    "JOIN rec_sources src ON src.id=i.source AND src.stage=0 WHERE i.stage=0 AND (src.active=1 OR "
    "src.id IN (SELECT id FROM rec_news_known WHERE stage=0)))",NULL);
  if (q && sqlite3_step(q)==SQLITE_ROW) s->bytes[RF_STORAGE_NEWS]=(uint64_t)sqlite3_column_int64(q,0);
  sqlite3_finalize(q);
  /* The video journal can be ready before REC creates the podcast schema. */
  q=pod_query(db,"SELECT 1 FROM sqlite_master WHERE type='table' AND name='podcast_files'",NULL);
  int rc=q ? sqlite3_step(q) : SQLITE_ERROR;
  sqlite3_finalize(q);
  if (rc==SQLITE_DONE) return 1;
  if (rc!=SQLITE_ROW) return 0;
  q=pod_query(db,"SELECT id,version,received FROM podcast_files WHERE memory=0 AND state='ready' ORDER BY id",NULL);
  if (!q) return 0;
  while ((rc=sqlite3_step(q))==SQLITE_ROW) {
    const char *id=(const char *)sqlite3_column_text(q,0),*version=(const char *)sqlite3_column_text(q,1);
    if (!pod_key(id) || !pod_key(version) || !storage_add(s,RF_STORAGE_AUDIO,id,version,(uint64_t)sqlite3_column_int64(q,2))) break;
  }
  sqlite3_finalize(q);
  return rc==SQLITE_DONE;
}

static int storage_snapshot(Engine *e,RFStorageReport *s)
{
  if (!storage_local(e,s)) return 0;
  for (RFMediaRecord *r=e->lane.records;r;r=r->next) {
    const RFMediaIntent *i=&r->value;
    if (i->request.action==RF_MEDIA_DEVICE_DOWNLOAD && i->transfer==RF_MEDIA_JOB_COMPLETE &&
        !storage_add(s,RF_STORAGE_VIDEO,i->id,i->source.revision,i->source.bytes)) return 0;
  }
  return 1;
}

static RFMediaResult storage_purge_local(Engine *e,RFStorageCategory category)
{
  RFMediaLane *lane=&e->lane;
  if (category==RF_STORAGE_VIDEO) {
    for (RFMediaRecord *r=lane->records;r;r=r->next) {
      const RFMediaIntent *i=&r->value;
      if (i->request.action!=RF_MEDIA_DEVICE_DOWNLOAD || i->transfer!=RF_MEDIA_JOB_COMPLETE) continue;
      RFMediaRequest remove={.action=RF_MEDIA_DEVICE_REMOVE,.key=i->source.item,.copy=i->source};
      RFMediaResult result=rf_media_device_control(lane,&remove);
      if (result!=RF_MEDIA_OK) return result;
    }
    return RF_MEDIA_OK;
  }
  RFStore *db=&lane->db;
  for (;;) {
    PodFile f={0}; PodPin pin={0};
    sqlite3_stmt *q=pod_query(db,"SELECT " POD_COLUMNS " FROM podcast_files WHERE state='ready' AND memory=0 LIMIT 1",NULL);
    int rc=q ? sqlite3_step(q) : SQLITE_ERROR;
    int valid=rc==SQLITE_ROW && pod_file_row(q,&f);
    sqlite3_finalize(q);
    if (rc==SQLITE_DONE) return RF_MEDIA_OK;
    if (!valid || !pod_pin_read(db,&pin)) return RF_MEDIA_IO;
    if (pod_pinned(&pin,&f)) return RF_MEDIA_BUSY;
    RFMediaResult result=pod_erase(lane->disk,&f);
    if (result!=RF_MEDIA_OK) return result;
    /* Keep an empty marker for this ref. Explicit Play/Download can replace
     * it, and a new enclosure is eligible again after the normal sweep. */
    pod_reset(&f);
    strcpy(f.state,"purged");
    if (!pod_save_change(&e->podcasts,db,&f)) return RF_MEDIA_IO;
  }
}

static RFMediaResult storage_remote(Engine *e,RFStorageReport *s,RFStorageCategory category,const char *basis)
{
  RFResponse response={0};
  char body[128];
  if (category) snprintf(body,sizeof body,"{\"category\":\"%s\",\"basis\":\"%.64s\"}",
      category==RF_STORAGE_REC_AUDIO ? "podcasts" : "youtube",basis);
  int sent=category ? rf_noc_request_kind(&e->lane.noc,"/api/rec/purge","rec-purge",body,&response) :
    rf_noc_request(&e->lane.noc,"/api/rec/storage",NULL,&response);
  RFMediaResult r=sent && response.status==200 ? RF_MEDIA_OK : rf_media_wire_http(sent,response.status);
  if (r==RF_MEDIA_OK) {
    cJSON *root=rf_media_wire_json(&response,2048);
    const char *audio=pod_string(root,"audioBasis"), *video=pod_string(root,"videoBasis");
    const char *keys[]={"news","podcasts","youtube"};
    if (!pod_key(audio) || !pod_key(video)) r=RF_MEDIA_CORRUPT;
    for (int i=0;i<3 && r==RF_MEDIA_OK;i++) {
      double n=cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(root,keys[i]));
      if (!(n>=0 && n<9.01e15 && n==(uint64_t)n)) r=RF_MEDIA_CORRUPT;
      else s->bytes[RF_STORAGE_REC_NEWS+i]=(uint64_t)n;
    }
    if (r==RF_MEDIA_OK) {
      strcpy(s->basis[RF_STORAGE_REC_AUDIO],audio);
      strcpy(s->basis[RF_STORAGE_REC_VIDEO],video);
      s->remote=1;
    }
    cJSON_Delete(root);
  }
  rf_noc_response_free(&response);
  return r;
}

static void storage_work(Engine *e)
{
  RFMediaWorker *w=e->owner;
  SDL_LockMutex(w->mutex);
  if (!w->status.storage.pending) { SDL_UnlockMutex(w->mutex); return; }
  RFStorageCategory category=w->storage_request;
  RFStorageReport previous=w->status.storage,s={0};
  int local_ready=w->status.device_ready;
  SDL_UnlockMutex(w->mutex);
  if (local_ready) s.local=storage_snapshot(e,&s);
  if (category==RF_STORAGE_AUDIO || category==RF_STORAGE_VIDEO) {
    RFMediaResult result=!s.local || strcmp(previous.basis[category],s.basis[category]) ? RF_MEDIA_STALE :
      storage_purge_local(e,category);
    usage(e);
    s=(RFStorageReport){.result=result};
    s.local=storage_snapshot(e,&s);
  }
  if (e->lane.access!=RF_ACCESS_REJECTED) {
    int remote=category>=RF_STORAGE_REC_AUDIO;
    RFMediaResult result=storage_remote(e,&s,remote ? category : RF_STORAGE_REFRESH,previous.basis[category]);
    if (remote) { s.result=result; e->need_catalog=1; }
    if (result==RF_MEDIA_DENIED) set_access(e,RF_ACCESS_REJECTED);
  } else if (category>=RF_STORAGE_REC_AUDIO) s.result=RF_MEDIA_DENIED;
  SDL_LockMutex(w->mutex);
  w->status.storage=s;
  w->status.usage=e->usage;
  ++w->status.revision;
  SDL_UnlockMutex(w->mutex);
}
