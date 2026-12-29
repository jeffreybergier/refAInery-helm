/* Included by rec_sync.h. Audio bytes and playback adapters are not part of
 * the REC projection. These are exact committed metadata and history only. */
// @relation(RF-SW-REC-POD-004, scope=range_start, role=Implementation)
static int podcast_schema(RFStore *db)
{
  return sql(db,
    "CREATE TABLE IF NOT EXISTS rec_config(stage INTEGER PRIMARY KEY,status TEXT);"
    "CREATE TABLE IF NOT EXISTS rec_pod_state(stage INTEGER PRIMARY KEY,status TEXT,version INTEGER);"
    "CREATE TABLE IF NOT EXISTS rec_news_known(stage INTEGER,id TEXT,PRIMARY KEY(stage,id));"
    "CREATE TABLE IF NOT EXISTS rec_shows(stage INTEGER,id TEXT,title TEXT,active INTEGER,known INTEGER,PRIMARY KEY(stage,id));"
    "CREATE TABLE IF NOT EXISTS rec_show_folders(stage INTEGER,source TEXT,id TEXT,title TEXT,parent TEXT,PRIMARY KEY(stage,source,id));"
    "CREATE INDEX IF NOT EXISTS rec_show_folder ON rec_show_folders(stage,id,source);"
    "CREATE TABLE IF NOT EXISTS rec_podcasts(stage INTEGER,id TEXT,ref TEXT,mime TEXT,bytes INTEGER,duration INTEGER,"
    "artwork TEXT,season INTEGER,episode INTEGER,read_at INTEGER,expires INTEGER,eligible INTEGER,position INTEGER,"
    "listened INTEGER,completed INTEGER,ordinal INTEGER,PRIMARY KEY(stage,id));"
    "CREATE INDEX IF NOT EXISTS rec_pod_queue ON rec_podcasts(stage,ordinal,id) WHERE ordinal>0;"
    "CREATE TABLE IF NOT EXISTS rec_pod_order(stage INTEGER,id TEXT,ordinal INTEGER,PRIMARY KEY(stage,id));"
    "CREATE TABLE IF NOT EXISTS rec_pod_pending(op TEXT PRIMARY KEY,id TEXT NOT NULL,action TEXT NOT NULL,"
    "before_id TEXT NOT NULL,until TEXT);"
    "CREATE TABLE IF NOT EXISTS rec_pod_schema(singleton INTEGER PRIMARY KEY,ready INTEGER NOT NULL);"
    "CREATE TABLE IF NOT EXISTS rec_retired_epochs(epoch TEXT PRIMARY KEY);"
    /* Keep the published rows, cursor and outbox. A partial pre-upgrade
     * snapshot cannot seed the new columns: start over once, then resume its
     * replacement on restart just like any other snapshot. */
    "UPDATE rec_state SET next=NULL WHERE stage=1 AND NOT EXISTS(SELECT 1 FROM rec_pod_schema);"
    "INSERT OR IGNORE INTO rec_news_known SELECT 0,id FROM rec_sources WHERE stage=0 "
    "AND NOT EXISTS(SELECT 1 FROM rec_pod_schema);"
    "INSERT OR IGNORE INTO rec_pod_schema VALUES(1,0);");
}

static int podcast_slots(const cJSON *row,const char *const *fields,size_t n)
{
  size_t present=0;
  for (size_t i=0;i<n;++i) present+=get(row,fields[i])!=NULL;
  return present==n ? 1 : present ? -1 : 0;
}

static int rec_uint(const cJSON *row,const char *field,int64_t *out)
{
  const cJSON *value=get(row,field);
  *out=number(row,field);
  return cJSON_IsNumber(value) && cJSON_GetNumberValue(value)==*out;
}

static int rec_config_row(RFStore *db,const cJSON *row,int stage)
{
  static const char *const fields[]={"newsStatus","podcastStatus","queueVersion"};
  int extended=podcast_slots(row,fields,sizeof fields/sizeof *fields);
  const char *status=str(row,"status"), *news=extended ? str(row,"newsStatus") : status;
  const char *podcast=extended ? str(row,"podcastStatus") : "setup";
  int64_t version=0;
  return status && news && podcast && extended>=0 && (!extended || rec_uint(row,"queueVersion",&version)) &&
    mail_sql(db,"INSERT OR REPLACE INTO rec_config VALUES(%d,%Q);"
      "INSERT OR REPLACE INTO rec_state VALUES(%d,%Q,NULL);"
      "INSERT OR REPLACE INTO rec_pod_state VALUES(%d,%Q,%lld)",stage,status,stage,news,stage,podcast,(long long)version);
}

static int rec_source_folders(RFStore *db,int stage,const char *id,const cJSON *folders,int podcast)
{
  const cJSON *f;
  const char *table=podcast ? "rec_show_folders" : "rec_folders";
  if (!cJSON_IsArray(folders) || !mail_sql(db,"DELETE FROM %s WHERE stage=%d AND source=%Q",table,stage,id)) return 0;
  cJSON_ArrayForEach(f,folders) {
    const char *parent=str_or(f,"parent");
    if (!key_ok(str(f,"id")) || !str(f,"title") || (*parent && !key_ok(parent)) || !mail_sql(db,
      "INSERT INTO %s VALUES(%d,%Q,%Q,%Q,%Q)",table,stage,id,str(f,"id"),str(f,"title"),parent)) return 0;
  }
  return 1;
}

static int rec_source_row(RFStore *db,const cJSON *row,int stage,const char *id,const char *title)
{
  static const char *const fields[]={"newsActive","newsKnown","podcastActive","podcastKnown","podcastTitle","podcastFolders"};
  int extended=podcast_slots(row,fields,sizeof fields/sizeof *fields);
  const cJSON *active=get(row,"active"), *news=get(row,"newsActive"), *news_known=get(row,"newsKnown");
  const cJSON *podcast=get(row,"podcastActive"), *pod_known=get(row,"podcastKnown");
  const char *pod_title=str(row,"podcastTitle");
  if (extended<0 || !cJSON_IsBool(active) || (extended &&
      (!cJSON_IsBool(news) || !cJSON_IsBool(news_known) || !cJSON_IsBool(podcast) || !cJSON_IsBool(pod_known) || !pod_title))) return 0;
  return mail_sql(db,"INSERT OR REPLACE INTO rec_sources VALUES(%d,%Q,%Q,%d,%d,%lld);"
    "DELETE FROM rec_news_known WHERE stage=%d AND id=%Q",stage,id,title,cJSON_IsTrue(extended ? news : active),
    cJSON_IsTrue(get(row,"failed")),(long long)number(row,"success"),stage,id) &&
    (extended && !cJSON_IsTrue(news_known) ? 1 : mail_sql(db,"INSERT INTO rec_news_known VALUES(%d,%Q)",stage,id)) &&
    rec_source_folders(db,stage,id,get(row,"folders"),0) &&
    (!extended || (mail_sql(db,"INSERT OR REPLACE INTO rec_shows VALUES(%d,%Q,%Q,%d,%d)",
      stage,id,pod_title,cJSON_IsTrue(podcast),cJSON_IsTrue(pod_known)) &&
      rec_source_folders(db,stage,id,get(row,"podcastFolders"),1)));
}

static int podcast_item_row(RFStore *db,const cJSON *row,int stage,const char *id)
{
  static const char *const numeric[]={"audioBytes","durationMs","season","episode","readAt","expiresAt",
    "positionMs","listenedAt","completedAt","queueIndex"};
  const cJSON *eligible=get(row,"eligible");
  const char *ref=str(row,"audioRef"), *mime=str(row,"audioMime"), *artwork=str(row,"artwork");
  long long v[sizeof numeric/sizeof *numeric];
  int extended=get(row,"audioRef") || get(row,"audioMime") || get(row,"artwork") || eligible;
  for (size_t i=0;i<sizeof numeric/sizeof *numeric;++i) extended|=get(row,numeric[i])!=NULL;
  if (!extended) return 1; /* Retain compatibility with News-only REC. */
  if (!ref || (*ref && !key_ok(ref)) || !mime || strlen(mime)>128 || !artwork || (*artwork && !key_ok(artwork)) ||
      !cJSON_IsBool(eligible)) return 0;
  for (size_t i=0;i<sizeof numeric/sizeof *numeric;++i) {
    int64_t n;
    if (!rec_uint(row,numeric[i],&n)) return 0;
    v[i]=(long long)n;
  }
  return mail_sql(db,"INSERT OR REPLACE INTO rec_podcasts VALUES(%d,%Q,%Q,%Q,%lld,%lld,%Q,"
    "%lld,%lld,%lld,%lld,%d,%lld,%lld,%lld,%lld);DELETE FROM rec_pod_order WHERE stage=%d AND id=%Q",
    stage,id,ref,mime,v[0],v[1],artwork,v[2],v[3],v[4],v[5],cJSON_IsTrue(eligible),v[6],v[7],v[8],v[9],stage,id) &&
    (!v[9] || mail_sql(db,"INSERT INTO rec_pod_order VALUES(%d,%Q,%lld)",stage,id,v[9]));
}
// @relation(RF-SW-REC-POD-004, scope=range_end)
