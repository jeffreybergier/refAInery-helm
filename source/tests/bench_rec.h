/* REC fixtures and content checks. Seed the ordinary committed projections. */
#define BENCH_PLAYLIST "ytp_bench_00"
#define BENCH_PLAYLIST_TITLE "Synthetic playlist 00: Field recordings"
#define BENCH_NOTES "# Synthetic broadcast notes"
#define BENCH_VIDEO "ytv_bench_000"
#define BENCH_VIDEO_TITLE "Synthetic video 000: Observatory camera"
#define BENCH_JOB "ytj_bench_failed"
#define BENCH_JOB_TITLE "Synthetic export: Thermal camera"
#ifdef RF_BENCH_EXTRAS
#define BENCH_DEVICE_JOB "ytj_bench_device"
#define BENCH_POD_PLAYED 1
#elif defined(RF_BENCH_LARGE)
#include "bench_large.h"
#else
#define BENCH_POD_PLAYED 0
#endif
#ifndef RF_BENCH_LARGE
enum { BENCH_EPISODES=6144, BENCH_PLAYLISTS=32, BENCH_VIDEOS=96, BENCH_HISTORY=16 };
#endif

static int bench_youtube_seed(App *app)
{
  RFMediaDisk *disk=NULL;
  RFMediaStore *writer=NULL;
  int ok=rf_media_disk_open(&disk,"helmbench-fixture")==RF_MEDIA_OK &&
    rf_media_store_open(&writer,&app->store,disk)==RF_MEDIA_OK;
#ifdef RF_BENCH_LARGE
  if (ok) ok=bench_large_catalog(writer);
#else
  for (int i=0; ok && i<BENCH_PLAYLISTS; ++i) {
    RFMediaRow row={.key.scope="rec",.refresh=RF_MEDIA_REFRESH_CURRENT,
      .playlist_kind=RF_MEDIA_PLAYLIST_ORDINARY,.entry_count=i==0 ? BENCH_VIDEOS : 0};
    snprintf(row.key.id,sizeof row.key.id,"ytp_bench_%02d",i);
    snprintf(row.entry.label.title,sizeof row.entry.label.title,"Synthetic playlist %02d: Field recordings",i);
    RFMediaChange change={RF_MEDIA_PLAYLISTS,row.key,0,&row};
    ok=rf_media_store_apply(writer,&change,1,NULL)==RF_MEDIA_OK;
  }
  for (int i=0; ok && i<BENCH_VIDEOS; ++i) {
    RFMediaRow item={.key.scope="rec",.entry.label.channel="Synthetic field station",
      .entry.duration_ms=(30+i)*1000,.source=RF_MEDIA_AVAILABLE};
    snprintf(item.key.id,sizeof item.key.id,"ytv_bench_%03d",i);
    snprintf(item.entry.label.title,sizeof item.entry.label.title,"Synthetic video %03d: Observatory camera",i);
    item.entry.label.item=item.key;
    RFMediaRow member={.key.scope="rec",.playlist={"rec",BENCH_PLAYLIST},.ordinal=(uint64_t)i,
      .entry=item.entry};
    snprintf(member.key.id,sizeof member.key.id,"yte_bench_%03d",i);
    RFMediaRow history={.key.scope="rec",.entry=item.entry,.activity_ms=1704153600000LL-i*1000,
      .completed=i==0};
    snprintf(history.key.id,sizeof history.key.id,"yth_bench_%03d",i);
    RFMediaChange changes[]={{RF_MEDIA_ITEMS,item.key,0,&item},{RF_MEDIA_OCCURRENCES,member.key,0,&member},
      {RF_MEDIA_HISTORY,history.key,0,&history}};
    ok=rf_media_store_apply(writer,changes,i<BENCH_HISTORY ? SDL_arraysize(changes) : 2,NULL)==RF_MEDIA_OK;
#ifdef RF_BENCH_EXTRAS
    /* A device job can fail before acquiring a REC copy. Keep its item
     * reference and error in the same shape as the worker's projection. */
    if (ok && i==0) {
      RFMediaRow device={.key={"device",BENCH_DEVICE_JOB},.entry=item.entry,
        .activity_ms=1704153600000LL,.state=RF_MEDIA_JOB_FAILED,.acquisition=RF_MEDIA_JOB_FAILED,
        .error=RF_MEDIA_MISSING,.eta_seconds=-1};
      RFMediaChange change={RF_MEDIA_DEVICE_JOBS,device.key,0,&device};
      ok=rf_media_store_apply(writer,&change,1,NULL)==RF_MEDIA_OK;
    }
#endif
  }
#endif
  if (ok) {
    RFMediaRow job={.key={"rec",BENCH_JOB},.entry.label.title=BENCH_JOB_TITLE,
      .activity_ms=1704153600000LL,.state=RF_MEDIA_JOB_FAILED,.job_failure=RF_MEDIA_JOB_NO_SPACE};
    RFMediaRow sync={.key=RF_MEDIA_SYNC_KEY,.refresh=RF_MEDIA_REFRESH_FAILED,
      .refreshed_ms=1704153600000LL,.sync_failure=RF_MEDIA_SYNC_NETWORK};
    RFMediaChange changes[]={{RF_MEDIA_REC_JOBS,job.key,0,&job},{RF_MEDIA_SYNC,sync.key,0,&sync}};
    ok=rf_media_store_apply(writer,changes,SDL_arraysize(changes),NULL)==RF_MEDIA_OK;
  }
  if (ok) ok=rf_media_store_upgrade_indexes(writer)==RF_MEDIA_OK;
  if (writer) rf_media_store_close(writer);
  if (disk) rf_media_disk_close(disk);
  return ok && rf_media_store_open(&app->media_store,&app->store,NULL)==RF_MEDIA_OK;
}

static int bench_rec_seed(App *app)
{
#ifdef RF_BENCH_LARGE
  return bench_large_podcasts(app->store.db) && bench_youtube_seed(app) && bench_large_check(app->store.db);
#else
  char *sql=sqlite3_mprintf(
    "BEGIN;INSERT OR REPLACE INTO rec_pod_state VALUES(0,'configured',1);"
    "WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<64) "
    "INSERT OR REPLACE INTO rec_shows SELECT 0,printf('%%064x',i),printf('Station %%02d',i),1,1 FROM n;"
    "INSERT OR REPLACE INTO rec_sources SELECT 0,id,title,0,0,0 FROM rec_shows WHERE stage=0;"
    "WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<%d) "
    "INSERT OR REPLACE INTO rec_items SELECT 0,printf('%%064x',1000+i),printf('%%064x',1+i%%64),"
    "1700000000000+i*60000,printf('Synthetic episode %%04d: Test broadcast',i),"
    "'Fixture','','','full','notes',0 FROM n;"
    "INSERT OR REPLACE INTO rec_bodies VALUES('notes','" BENCH_NOTES "',%d);"
    "INSERT OR REPLACE INTO rec_podcasts(stage,id,ref,eligible,duration) "
    "SELECT 0,id,id,1,1800000 FROM rec_items WHERE stage=0;COMMIT;",BENCH_EPISODES,(int)strlen(BENCH_NOTES));
  int ok=sql && sqlite3_exec(app->store.db,sql,NULL,NULL,NULL)==SQLITE_OK;
  sqlite3_free(sql);
  return ok && bench_youtube_seed(app);
#endif
}

static int bench_rec_route(const Pane *p, RFWorkspace workspace, RFDestination route)
{ return p->module==RF_REC && p->workspace==workspace && p->media_route==route; }

static int bench_rec_menu(App *app)
{
  const Pane *p=app->pane;
  return bench_rec_route(p,REC_MEDIA,LINK_REC) && p->count>2 && p->media &&
    p->media->lines[1].value==LINK_REC_PODCASTS && p->media->lines[2].value==LINK_REC_YOUTUBE;
}

static int bench_podcasts(App *app)
{
  const Pane *p=app->pane;
  return bench_rec_route(p,REC_SOURCES,LINK_REC_PODCASTS) && p->rec.podcast && p->rec.n &&
    !strcmp(p->rec.rows[0].id,"up-next") &&
#ifdef RF_BENCH_LARGE
    p->count==40+(int)SDL_arraysize(rec_podcast_menu);
#else
    p->count>=64;
#endif
}

static int bench_episode_list(App *app, const char *scope, int expected)
{
  const Pane *p=app->pane;
  if (p->module!=RF_REC || p->workspace!=REC_ITEMS || !p->rec.podcast ||
      strcmp(p->thread,scope) || p->count!=expected) return 0;
  RFRange rows=rf_list_range(&p->lv,list_height(app),row_height(app),total_rows(app));
  return bench_window_contains(rows,p->rec.first,p->rec.n) &&
    !strncmp(p->rec.rows[rows.first-(size_t)p->rec.first].title,"Synthetic episode ",18);
}

#ifdef RF_BENCH_LARGE
static int bench_large_all(App *app) { return bench_episode_list(app,"all",LARGE_ACTIVE); }
static int bench_episodes(App *app) { return bench_episode_list(app,"up-next",LARGE_QUEUE); }
#else
static int bench_episodes(App *app) { return bench_episode_list(app,"up-next",BENCH_EPISODES-BENCH_POD_PLAYED); }
#endif

static int bench_notes(App *app)
{
  const Pane *p=app->pane;
  const char *text=p->rec.loaded ? rf_md_copy(&p->rec.document,0) : NULL;
  return p->module==RF_REC && p->workspace==REC_READER && p->rec.podcast &&
    !strcmp(p->title,"Synthetic episode 0001: Test broadcast") && text && !strcmp(text,BENCH_NOTES);
}

static int bench_youtube(App *app)
{
  const Pane *p=app->pane;
  const RFMediaPane *v=p->media;
  return bench_rec_route(p,REC_MEDIA,LINK_REC_YOUTUBE) && v && v->count==MEDIA_PAGE &&
    v->next.key.id[0] && !strcmp(v->rows[0].key.id,BENCH_PLAYLIST) &&
    !strcmp(v->rows[0].entry.label.title,BENCH_PLAYLIST_TITLE);
}

static int bench_playlist(App *app)
{
  const Pane *p=app->pane;
  const RFMediaPane *v=p->media;
  if (!bench_rec_route(p,REC_MEDIA,LINK_REC_PLAYLIST) || !v || p->count!=BENCH_VIDEOS ||
      strcmp(v->key.id,BENCH_PLAYLIST)) return 0;
  RFRange rows=rf_list_range(&p->lv,list_height(app),row_height(app),total_rows(app));
  return bench_window_contains(rows,v->first,v->loaded) &&
    !strncmp(v->videos[rows.first-(size_t)v->first].label.title,"Synthetic video ",16);
}

static int bench_video_dialog(App *app)
{
  const Pane *p=app->pane;
  if (!bench_playlist(app) || !p->video_dialog) return 0;
  const RFMediaVideo *target=&p->media->target;
  /* The real offline dialog shows Download unavailable, not a fabricated
   * actionable download. Its message is above the visible Cancel control. */
  SDL_Rect cancel;
  return !strcmp(target->label.item.id,BENCH_VIDEO) && !strcmp(target->label.title,BENCH_VIDEO_TITLE) &&
    rf_video_state(target)==VIDEO_MISSING && box_for(app,ELEM_VIDEO_DISMISS,&cancel) &&
    cancel.y+cancel.h+p->presentation.offset<=app->height;
}

static int bench_storage(App *app)
{
  const Pane *p=app->pane;
  const RFMediaPane *v=p->media;
  return bench_rec_route(p,REC_MEDIA,LINK_REC_DOWNLOADS) && v && p->count==9 &&
    !strcmp(v->lines[0].title,"THIS DEVICE") && !strcmp(v->lines[4].title,"REC SERVER");
}
