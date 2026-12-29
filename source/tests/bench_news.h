/* NEWS and podcast preference projections, distinct from the old Up Next fixture. */
#define BENCH_NEWS_FEED "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
#define BENCH_NEWS_TITLE "Synthetic news 096: Survey notebook"
#define BENCH_NEWS_HEAD "Seismic survey notebook"
#define BENCH_NEWS_TAIL "End of synthetic news report N96"
enum { BENCH_NEWS=96, BENCH_FEEDS=32 };

static int bench_news_seed(RFStore *store)
{
  char *sql=sqlite3_mprintf(
    "BEGIN;INSERT OR REPLACE INTO rec_state VALUES(0,'configured','');"
    "INSERT OR REPLACE INTO rec_sources VALUES(0,'" BENCH_NEWS_FEED "','Field Station Dispatches',1,0,1);"
    "WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<%d-1) "
    "INSERT OR REPLACE INTO rec_sources SELECT 0,printf('%%064x',20000+i),printf('Synthetic feed %%02d',i),1,0,1 FROM n;"
    "INSERT OR REPLACE INTO rec_news_known SELECT 0,id FROM rec_sources WHERE stage=0 AND active=1;"
    /* Already read: exercising the real open route need not enqueue a write. */
    "WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<%d) "
    "INSERT OR REPLACE INTO rec_items SELECT 0,printf('%%064x',21000+i),'" BENCH_NEWS_FEED "',"
    "1700000000000+i*60000,printf('Synthetic news %%03d: Survey notebook',i),'Reporter','','Station notes',"
    "'full','bench-news-body',1 FROM n;"
    "WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<56),"
    "body(md) AS (SELECT '# " BENCH_NEWS_HEAD "'||char(10,10)||group_concat("
    "printf('## Station %%02d'||char(10,10)||'**Observation %%03d:** Basalt samples at point %%03d were logged with the evening readings.',i,i*3,i*7),"
    "char(10,10))||char(10,10)||'" BENCH_NEWS_TAIL "' FROM n) "
    "INSERT OR REPLACE INTO rec_bodies SELECT 'bench-news-body',md,length(md) FROM body;"
    "INSERT OR REPLACE INTO documents SELECT 3,id,ref,'',-1,'rf-md-1',ref,1,'',bytes,NULL,'[]','','' "
    "FROM rec_items JOIN rec_bodies USING(ref) WHERE stage=0 AND source='" BENCH_NEWS_FEED "';"
    /* Readable local settings, with no podcast worker, network, or cached audio. */
    "CREATE TABLE IF NOT EXISTS podcast_settings(singleton INTEGER PRIMARY KEY,allow_other,wifi,usage,available,persisted,error);"
    "INSERT OR REPLACE INTO podcast_settings VALUES(1,0,-1,0,67108864,-1,'');COMMIT;",BENCH_FEEDS,BENCH_NEWS);
  int ok=sql && bench_sql(store,sql);
  sqlite3_free(sql);
  return ok;
}

static int bench_news_feeds(App *app)
{
  const Pane *p=app->pane;
  const RFRecView *v=&p->rec;
  return bench_rec_route(p,REC_SOURCES,LINK_REC_NEWS) && !v->podcast && p->count==BENCH_FEEDS+3 &&
    v->first==0 && v->n>3 && !strcmp(v->rows[3].id,BENCH_NEWS_FEED) &&
    !strcmp(v->rows[3].title,"Field Station Dispatches");
}

static int bench_news_articles(App *app)
{
  const Pane *p=app->pane;
  const RFRecView *v=&p->rec;
  RFRange rows=bench_visible_rows(app);
  return p->module==RF_REC && p->workspace==REC_ITEMS && !v->podcast &&
    !strcmp(p->thread,BENCH_NEWS_FEED) && p->count==BENCH_NEWS && bench_window_contains(rows,v->first,v->n) &&
    !strncmp(v->rows[rows.first-(size_t)v->first].title,"Synthetic news ",15);
}

static int bench_article(App *app)
{
  const Pane *p=app->pane;
  const RFRecView *v=&p->rec;
  return p->module==RF_REC && p->workspace==REC_READER && !v->podcast && v->loaded && v->seen &&
    v->doc_state==RF_DOC_READY && !strcmp(p->title,BENCH_NEWS_TITLE) &&
    bench_document_content(app,&v->document,BENCH_NEWS_HEAD,BENCH_NEWS_TAIL);
}

static int bench_podcast_pref(App *app,int allow_other)
{
  const Pane *p=app->pane;
  const RFPodSettings *s=&p->rec.settings;
  return p->module==RF_REC && p->workspace==REC_POD_SETTINGS && p->rec.podcast &&
    p->count==POD_SETTINGS_ROWS && s->ready && s->allow_other==allow_other &&
    s->wifi==-1 && s->usage==0 && s->available==67108864 && !s->error[0];
}

static int bench_podcast_settings(App *app) { return bench_podcast_pref(app,0); }
static int bench_podcast_other(App *app) { return bench_podcast_pref(app,1); }
