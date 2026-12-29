/* Opt-in host benchmark. Seed real payloads and keys through the store API,
 * not synthetic SQLite payload blobs. The fixture starts with the legacy schema. */
static double monotonic_ms(void)
{
  struct timespec now;
  assert(clock_gettime(CLOCK_MONOTONIC,&now)==0);
  return now.tv_sec*1000.0+now.tv_nsec/1000000.0;
}

static void bench_catalog_seed(RFMediaStore *writer,RFMediaKey playlist,int members)
{
  enum { BATCH=128, VIDEOS=5000 };
  RFMediaRow *rows=calloc(BATCH,sizeof *rows);
  RFMediaChange changes[BATCH];
  assert(rows);
  RFMediaRow list={.key=playlist,.entry_count=(uint64_t)members,.refresh=RF_MEDIA_REFRESH_CURRENT,
    .entry.label.title="Synthetic YouTube catalog"};
  RFMediaRow copy={.key={"rec","ytv_00000"},.device_playable=1,.entry.copy={.item={"rec","ytv_00000"},
    .representation={"rec","rcf_fixture"},.revision="rv_fixture",.mime="video/mp4",.bytes=400}};
  RFMediaChange initial[]={put(RF_MEDIA_PLAYLISTS,&list),put(RF_MEDIA_DEVICE_COPIES,&copy)};
  assert(rf_media_store_apply(writer,initial,2,"benchmark-checkpoint")==RF_MEDIA_OK);
  for (int kind=0;kind<2;++kind) {
    int total=kind ? members : VIDEOS;
    for (int start=0;start<total;start+=BATCH) {
      int n=total-start<BATCH ? total-start : BATCH;
      for (int i=0;i<n;++i) {
        int ordinal=start+i;
        RFMediaRow *row=&rows[i];
        *row=(RFMediaRow){.key.scope="rec",.entry.label.channel="Synthetic field station",
          .entry.duration_ms=600000};
        snprintf(row->key.id,sizeof row->key.id,kind ? "yte_%05d" : "ytv_%05d",ordinal);
        snprintf(row->entry.label.title,sizeof row->entry.label.title,"Synthetic video %05d: Observatory camera",ordinal);
        if (kind) {
          row->ordinal=(uint64_t)ordinal;
          row->playlist=playlist;
          int video=ordinal%100==1 ? 0 : 1+ordinal%(VIDEOS-1);
          if (ordinal%100) {
            row->entry.label.item=key("rec","video");
            snprintf(row->entry.label.item.id,sizeof row->entry.label.item.id,"ytv_%05d",video);
          }
        } else row->entry.label.item=row->key;
        changes[i]=put(kind ? RF_MEDIA_OCCURRENCES : RF_MEDIA_ITEMS,row);
      }
      assert(rf_media_store_apply(writer,changes,(size_t)n,NULL)==RF_MEDIA_OK);
    }
  }
  free(rows);
}

static void bench_catalog_read(RFMediaStore *reader,RFMediaKey playlist,int members,const char *phase)
{
  RFMediaVideo window[12];
  RFMediaRow row;
  int count=0, loaded=0;
  double start=monotonic_ms();
  assert(rf_media_store_get(reader,RF_MEDIA_PLAYLISTS,&playlist,&row)==RF_MEDIA_OK);
  double listing=monotonic_ms();
  assert(rf_media_store_video_count(reader,&playlist,&count)==RF_MEDIA_OK && count==members-members/100);
  double counting=monotonic_ms();
  assert(rf_media_store_video_window(reader,&playlist,NULL,count-12,window,12,&loaded)==RF_MEDIA_OK && loaded==12);
  double end=monotonic_ms();
  assert(row.device_count==(uint64_t)members/100 && window[11].ordinal==(uint64_t)members-1);
  printf("%s: playlist_ms=%.3f count_ms=%.3f deep_window_ms=%.3f\n",phase,listing-start,counting-listing,end-counting);
}

static void bench_media_open(void)
{
  enum { MEMBERS=50000 };
  char path[]="./media-open-bench-XXXXXX";
  int fd=mkstemp(path);
  assert(fd>=0 && close(fd)==0);
  RFStore db, ui, peer;
  RFMediaStore *writer=NULL, *reader=NULL;
  RFMediaDisk disk={0};
  RFMediaKey playlist={"rec","ytp_large"};
  assert(rf_store_open(&db,path)==SQLITE_OK);
  assert(rf_media_store_open(&writer,&db,&disk)==RF_MEDIA_OK);
  bench_catalog_seed(writer,playlist,MEMBERS);
  assert(rf_store_open(&ui,path)==SQLITE_OK && rf_store_open(&peer,path)==SQLITE_OK);
  assert(sqlite3_exec(peer.db,"BEGIN IMMEDIATE",NULL,NULL,NULL)==SQLITE_OK);
  double start=monotonic_ms();
  assert(rf_media_store_open(&reader,&ui,NULL)==RF_MEDIA_OK);
  printf("sqlite=%s occurrences=%d locked_reader_open_ms=%.3f\n",sqlite3_libversion(),MEMBERS,monotonic_ms()-start);
  bench_catalog_read(reader,playlist,MEMBERS,"legacy under writer lock");
  assert(sqlite3_exec(peer.db,"COMMIT",NULL,NULL,NULL)==SQLITE_OK);
  struct stat before, after;
  assert(sqlite3_wal_checkpoint_v2(peer.db,NULL,SQLITE_CHECKPOINT_TRUNCATE,NULL,NULL)==SQLITE_OK);
  assert(stat(path,&before)==0);
  start=monotonic_ms();
  assert(rf_media_store_upgrade_indexes(writer)==RF_MEDIA_OK);
  printf("optional_worker_maintenance_ms=%.3f\n",monotonic_ms()-start);
  bench_catalog_read(reader,playlist,MEMBERS,"same reader after optional maintenance");
  assert(sqlite3_wal_checkpoint_v2(peer.db,NULL,SQLITE_CHECKPOINT_TRUNCATE,NULL,NULL)==SQLITE_OK);
  assert(stat(path,&after)==0);
  printf("checkpointed_growth_bytes=%lld\n",(long long)(after.st_size-before.st_size));
  rf_media_store_close(reader);
  rf_media_store_close(writer);
  rf_store_close(&peer);
  rf_store_close(&ui);
  rf_store_close(&db);
  assert(unlink(path)==0);
}
