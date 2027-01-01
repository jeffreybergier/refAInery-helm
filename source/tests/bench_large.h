/* v11 only. Keep the large fixture out of the historical v3 workload. */
enum { BENCH_EPISODES=16384, LARGE_ACTIVE=14336, LARGE_QUEUE=16,
       BENCH_PLAYLISTS=16, BENCH_VIDEOS=512 };

/* The cold queue is sparse. Most unseen keys belong to inactive shows;
 * All is the long list. Tie dates in groups of four to exercise the ID key. */
#define LARGE_EP_SUFFIX " — 海辺の観測所 / A long field report from the southern coast"
static int bench_large_podcasts(sqlite3 *db)
{
  char *sql=sqlite3_mprintf(
    "BEGIN;INSERT INTO rec_pod_state VALUES(0,'configured',1);"
    "WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<64) "
    "INSERT INTO rec_shows SELECT 0,printf('%%064x',i),printf('Station %%02d',i),i<=40,i<=40 FROM n;"
    "INSERT INTO rec_sources SELECT 0,id,title,0,0,0 FROM rec_shows;"
    "WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<%d) "
    "INSERT INTO rec_items SELECT 0,printf('%%064x',1000+i),printf('%%064x',"
    "CASE WHEN i>%d THEN 41+i%%24 WHEN i%%2=0 THEN 1+(i/2)%%4 "
    "WHEN i%%5=1 THEN 5+(i/10)%%8 ELSE 13+(i/2)%%28 END),"
    "1700000000000+((i-1)/4)*60000,printf('Synthetic episode %%04d: Test broadcast',i)"
    "||CASE WHEN i%%5=0 THEN '" LARGE_EP_SUFFIX "' ELSE '' END,"
    "'Fixture','','','full',printf('notes-%%d',i),i<=%d AND (i-1)%%%d!=0 FROM n;"
    "INSERT INTO rec_bodies VALUES('notes-1','" BENCH_NOTES "',%d);"
    "WITH notes AS (SELECT ref,ref||substr(replace(hex(zeroblob(110)),'00',' A field report from the coast, with notes on the evening sky.'),"
    "1,CASE WHEN rowid%%20=0 THEN 4096 WHEN rowid%%4=0 THEN 896 ELSE 200 END) AS body "
    "FROM rec_items WHERE rowid BETWEEN 2 AND 640) "
    "INSERT INTO rec_bodies SELECT ref,body,length(body) FROM notes;"
    "INSERT INTO rec_podcasts(stage,id,ref,eligible,duration,artwork,position,listened) "
    "SELECT 0,id,id,1,1800000+rowid%%60*60000,CASE WHEN rowid%%10!=0 THEN id ELSE '' END,"
    "CASE WHEN ref='notes-897' THEN 900000 ELSE 0 END,CASE WHEN ref='notes-897' THEN stamp ELSE 0 END FROM rec_items;"
    "COMMIT;",BENCH_EPISODES,LARGE_ACTIVE,LARGE_ACTIVE,LARGE_ACTIVE/LARGE_QUEUE,(int)strlen(BENCH_NOTES));
  int ok=sql && sqlite3_exec(db,sql,NULL,NULL,NULL)==SQLITE_OK;
  sqlite3_free(sql);
  return ok;
}

/* Apply bounded batches through the real store. One transaction per video
 * would make the phone spend most of the run syncing the fixture to disk. */
typedef struct {
  RFMediaRow rows[64];
  RFMediaChange changes[64];
  size_t used;
} BenchMediaBatch;

static int bench_flush_media(RFMediaStore *writer, BenchMediaBatch *batch)
{
  if (batch->used && rf_media_store_apply(writer,batch->changes,batch->used,NULL)!=RF_MEDIA_OK) return 0;
  batch->used=0;
  return 1;
}

static int bench_add_media(RFMediaStore *writer, BenchMediaBatch *batch, RFMediaTable table, const RFMediaRow *row)
{
  size_t i=batch->used++;
  batch->rows[i]=*row;
  batch->changes[i]=(RFMediaChange){table,row->key,0,&batch->rows[i]};
  return batch->used<SDL_arraysize(batch->rows) || bench_flush_media(writer,batch);
}

#define LARGE_VIDEO_SUFFIX " — 夜の観測記録 / Cameras on the north ridge after sunset"
static void bench_large_title(char *title, size_t cap, int i)
{
  snprintf(title,cap,"Synthetic video %03d: Observatory camera%s",i,i%4==1 ? LARGE_VIDEO_SUFFIX : "");
}

static int bench_large_catalog(RFMediaStore *writer)
{
  BenchMediaBatch *batch=calloc(1,sizeof *batch);
  if (!batch) return 0;
  int ok=1, next=0;
  for (int p=0;ok && p<BENCH_PLAYLISTS;++p) {
    int entries=p==0 ? BENCH_VIDEOS : p==1 ? 248 : p==2 ? 108 : 12+p;
    RFMediaRow list={.key.scope="rec",.refresh=RF_MEDIA_REFRESH_CURRENT,
      .playlist_kind=RF_MEDIA_PLAYLIST_ORDINARY,.entry_count=(uint64_t)entries};
    snprintf(list.key.id,sizeof list.key.id,"ytp_bench_%02d",p);
    snprintf(list.entry.label.title,sizeof list.entry.label.title,"Synthetic playlist %02d: Field recordings",p);
    ok=bench_add_media(writer,batch,RF_MEDIA_PLAYLISTS,&list);
    for (int j=0;ok && j<entries;++j) {
      /* Every third entry in later lists also occurs in the first. */
      int shared=p && j%3==0, i=shared ? (j+17*p)%BENCH_VIDEOS : next++;
      RFMediaRow item={.key.scope="rec",.entry.label.channel="Synthetic field station",
        .entry.duration_ms=(30+i)*1000,.source=RF_MEDIA_AVAILABLE};
      snprintf(item.key.id,sizeof item.key.id,"ytv_bench_%03d",i);
      bench_large_title(item.entry.label.title,sizeof item.entry.label.title,i);
      item.entry.label.item=item.key;
      RFMediaRow member={.key.scope="rec",.playlist=list.key,.ordinal=(uint64_t)j,.entry=item.entry};
      snprintf(member.key.id,sizeof member.key.id,"yte_bench_%03d",p*BENCH_VIDEOS+j);
      ok=(shared || bench_add_media(writer,batch,RF_MEDIA_ITEMS,&item)) &&
        bench_add_media(writer,batch,RF_MEDIA_OCCURRENCES,&member);
    }
  }
  if (ok) ok=bench_flush_media(writer,batch);
  free(batch);
  return ok;
}

/* Verify the committed shape before timing, including rows outside the
 * touched windows. A short or accidentally uniform fixture is not a run. */
static int bench_large_check(sqlite3 *db)
{
  sqlite3_stmt *s=NULL;
  const char *sql=
    "SELECT count(*),sum(seen=0),sum(progress),count(DISTINCT source),"
    "(SELECT count(*) FROM rec_bodies),"
    "(SELECT count(*) FROM media_rows_v1 WHERE kind=1),"
    "(SELECT count(DISTINCT parent_id) FROM media_rows_v1 WHERE kind=1),"
    "(SELECT count(DISTINCT item_id) FROM media_rows_v1 WHERE kind=1) "
    "FROM rec_list_keys k JOIN rec_shows h ON h.id=k.source AND h.stage=0 AND h.active=1";
  int ok=sqlite3_prepare_v2(db,sql,-1,&s,NULL)==SQLITE_OK && sqlite3_step(s)==SQLITE_ROW &&
    sqlite3_column_int(s,0)==LARGE_ACTIVE && sqlite3_column_int(s,1)==LARGE_QUEUE &&
    sqlite3_column_int(s,2)==1 && sqlite3_column_int(s,3)==40 && sqlite3_column_int(s,4)==640 &&
    sqlite3_column_int(s,5)==1141 && sqlite3_column_int(s,6)==BENCH_PLAYLISTS && sqlite3_column_int(s,7)==927;
  sqlite3_finalize(s);
  return ok;
}
