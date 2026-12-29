/* SQLite is the mailbox and a replaceable file index, not audio storage or
 * an authority for REC reads. The worker reads only the committed generation. */
#include "podcast_snapshot_schema.h"
#define POD_META " FROM rec_podcasts p JOIN rec_items i ON i.stage=0 AND i.id=p.id" \
  " LEFT JOIN rec_shows h ON h.stage=0 AND h.id=i.source "
#define POD_ELIGIBLE "(coalesce(h.active,0)=1 AND i.read=0 AND p.eligible=1)"
#define POD_COLUMNS "id,ref,version,mime,bytes,received,state,error,hash,retry,attempt,mode,memory,temporary,was_active,verified"

enum { POD_AUTO, POD_DOWNLOAD, POD_PLAY };

typedef struct {
  char id[65],ref[65],version[65],mime[128],state[16],error[96],hash[65],verified[37];
  uint64_t bytes,received;
  int64_t retry;
  int attempt,mode,memory,temporary,was_active;
} PodFile;

typedef struct { char ref[65]; int eligible,active; int64_t expires; } PodEpisode;

typedef struct { char id[65],ref[65],token[37]; int retained; } PodPin;

static int64_t pod_now(void)
{
  struct timeval t={0};
  return gettimeofday(&t,NULL)==0 ? (int64_t)t.tv_sec*1000+t.tv_usec/1000 : 0;
}

/* Tags process-local pins and verified projections. A crash/reload cannot
 * restore a pin or publish a vanished memory-backed copy from SQLite. */
static const char *pod_process(void)
{
  static SDL_SpinLock lock;
  static char id[37];
  SDL_AtomicLock(&lock);
  if (!*id) uuid(id);
  SDL_AtomicUnlock(&lock);
  return id;
}

static const char *pod_col(sqlite3_stmt *s,int col)
{
  const unsigned char *p=sqlite3_column_text(s,col);
  return p ? (const char *)p : "";
}

static int pod_take_text(sqlite3_stmt *s,int col,char *out,size_t cap)
{
  const char *p=pod_col(s,col);
  size_t n=(size_t)sqlite3_column_bytes(s,col);
  if (n>=cap || strlen(p)!=n) return 0;
  memcpy(out,p,n+1);
  return 1;
}

static int pod_sql(RFStore *db,const char *format,...)
{
  va_list args;
  va_start(args,format);
  char *sql=sqlite3_vmprintf(format,args);
  va_end(args);
  int ok=sql && sqlite3_exec(db->db,sql,NULL,NULL,NULL)==SQLITE_OK;
  sqlite3_free(sql);
  return ok;
}

static sqlite3_stmt *pod_query(RFStore *db,const char *sql,const char *id)
{
  sqlite3_stmt *s=NULL;
  if (sqlite3_prepare_v2(db->db,sql,-1,&s,NULL)!=SQLITE_OK ||
      (id && sqlite3_bind_text(s,1,id,-1,SQLITE_TRANSIENT)!=SQLITE_OK)) {
    sqlite3_finalize(s);
    return NULL;
  }
  return s;
}

static int pod_schema(RFStore *db)
{
  /* The catalog has its own readiness; the REC owner can publish its core
   * schema later. Never install triggers or run podcast work against an
   * incomplete core. Reopens of an upgraded profile need no writer lock. */
  sqlite3_stmt *s=pod_query(db,"SELECT count(*) FILTER(WHERE type='table' AND name IN "
    "('rec_items','rec_sources','rec_shows','rec_podcasts')), count(*) FILTER(WHERE type='trigger' "
    "AND name='podcast_snapshot_settings') FROM sqlite_master",NULL);
  int core=0,installed=0;
  if (s && sqlite3_step(s)==SQLITE_ROW) {
    core=sqlite3_column_int(s,0)==4;
    installed=sqlite3_column_int(s,1)>0;
  }
  sqlite3_finalize(s);
  if (!core || installed) return core;
  if (rf_store_begin(db)!=SQLITE_OK) return 0;
  int ok=sqlite3_exec(db->db,
    "CREATE TABLE IF NOT EXISTS podcast_files(id TEXT PRIMARY KEY,ref TEXT NOT NULL,version TEXT NOT NULL,"
      "mime TEXT NOT NULL,bytes INTEGER NOT NULL,received INTEGER NOT NULL,state TEXT NOT NULL,error TEXT NOT NULL,"
      "hash TEXT NOT NULL,retry INTEGER NOT NULL,attempt INTEGER NOT NULL,mode INTEGER NOT NULL,"
      "memory INTEGER NOT NULL,temporary INTEGER NOT NULL,was_active INTEGER NOT NULL,verified TEXT NOT NULL);"
    "CREATE INDEX IF NOT EXISTS podcast_explicit ON podcast_files(mode,id) WHERE mode>0 AND state IN ('pending','failed');"
    "CREATE INDEX IF NOT EXISTS podcast_ready ON podcast_files(id,ref) WHERE state='ready';"
    "CREATE TABLE IF NOT EXISTS podcast_settings(singleton INTEGER PRIMARY KEY CHECK(singleton=1),"
      "allow_other INTEGER NOT NULL,wifi INTEGER NOT NULL,usage INTEGER NOT NULL,available INTEGER NOT NULL,"
      "persisted INTEGER NOT NULL,error TEXT NOT NULL);"
    "INSERT OR IGNORE INTO podcast_settings VALUES(1,0,-1,0,-1,-1,'');"
    "CREATE TABLE IF NOT EXISTS podcast_control(singleton INTEGER PRIMARY KEY CHECK(singleton=1),"
      "id TEXT NOT NULL,ref TEXT NOT NULL,owner TEXT NOT NULL,token TEXT NOT NULL,"
      "retained INTEGER NOT NULL,persist INTEGER NOT NULL);"
    "INSERT OR IGNORE INTO podcast_control VALUES(1,'','','','',0,0);"
    "CREATE TABLE IF NOT EXISTS podcast_requests(id TEXT PRIMARY KEY,mode INTEGER NOT NULL,owner TEXT NOT NULL);",
    NULL,NULL,NULL)==SQLITE_OK && pod_snapshot_schema(db);
  if (ok && rf_store_commit(db)==SQLITE_OK) return 1;
  rf_store_rollback(db);
  return 0;
}

static int pod_episode(RFStore *db,const char *id,PodEpisode *p)
{
  sqlite3_stmt *s=pod_query(db,"SELECT p.ref," POD_ELIGIBLE ",coalesce(h.active,0),p.expires"
    POD_META "WHERE p.stage=0 AND p.id=?1",id);
  int step=s ? sqlite3_step(s) : SQLITE_ERROR;
  if (step==SQLITE_ROW) {
    if (!pod_take_text(s,0,p->ref,sizeof p->ref) || !pod_key(p->ref)) *p=(PodEpisode){0};
    else {
      p->eligible=sqlite3_column_int(s,1);
      p->active=sqlite3_column_int(s,2);
      p->expires=sqlite3_column_int64(s,3);
    }
  }
  sqlite3_finalize(s);
  return step==SQLITE_ROW ? !!*p->ref : step==SQLITE_DONE ? 0 : -1;
}

static int pod_pin_read(RFStore *db,PodPin *pin)
{
  sqlite3_stmt *s=pod_query(db,"SELECT id,ref,token,retained FROM podcast_control WHERE singleton=1 AND owner=?1",pod_process());
  int step=s ? sqlite3_step(s) : SQLITE_ERROR;
  if (step==SQLITE_ROW) {
    pin->retained=sqlite3_column_int(s,3);
    if (!pod_take_text(s,0,pin->id,sizeof pin->id) || !pod_take_text(s,1,pin->ref,sizeof pin->ref) ||
        !pod_take_text(s,2,pin->token,sizeof pin->token)) *pin=(PodPin){0};
  }
  sqlite3_finalize(s);
  return step==SQLITE_ROW || step==SQLITE_DONE;
}

static int pod_pinned(const PodPin *pin,const PodFile *f)
{
  return *pin->token && !strcmp(pin->id,f->id) && !strcmp(pin->ref,f->ref);
}

static int pod_retained(const PodEpisode *p,int64_t now)
{
  return p->active && (p->eligible || (now>0 && p->expires>now));
}

static int pod_has_copy(const PodFile *f)
{
  return f->bytes>0 && f->bytes<=POD_MAX && pod_key(f->id) && pod_key(f->ref) &&
    pod_key(f->version) && pod_mime(f->mime) && (!f->memory || f->bytes<=POD_STREAM_MAX);
}

static RFMediaCopy pod_copy(const PodFile *f)
{
  RFMediaCopy c={.item={.scope="podcast"},.bytes=f->bytes};
  strcpy(c.item.id,f->id);
  strcpy(c.representation.scope,f->memory ? "podcast-stream" : "podcast");
  strcpy(c.representation.id,f->ref);
  strcpy(c.revision,f->version);
  strcpy(c.mime,f->mime);
  return c;
}

static int pod_file_row(sqlite3_stmt *s,PodFile *f)
{
  if (!pod_take_text(s,0,f->id,sizeof f->id) || !pod_key(f->id)) return 0;
  if (!pod_take_text(s,1,f->ref,sizeof f->ref) || !pod_key(f->ref) ||
      !pod_take_text(s,2,f->version,sizeof f->version) || !pod_take_text(s,3,f->mime,sizeof f->mime) ||
      !pod_take_text(s,6,f->state,sizeof f->state) || !pod_take_text(s,7,f->error,sizeof f->error) ||
      !pod_take_text(s,8,f->hash,sizeof f->hash) || !pod_take_text(s,15,f->verified,sizeof f->verified)) return 0;
  f->bytes=(uint64_t)sqlite3_column_int64(s,4); f->received=(uint64_t)sqlite3_column_int64(s,5);
  f->retry=sqlite3_column_int64(s,9); f->attempt=sqlite3_column_int(s,10);
  f->mode=sqlite3_column_int(s,11); f->memory=sqlite3_column_int(s,12);
  f->temporary=sqlite3_column_int(s,13); f->was_active=sqlite3_column_int(s,14);
  return f->attempt>=0 && f->attempt<=120 && f->received<=f->bytes && f->bytes<=POD_MAX;
}

static int pod_file_poll(RFStore *db,const char *id,PodFile *f,int *waiting)
{
  /* Read the file and the current play request from the same SQLite snapshot.
   * The worker may publish a retry and consume the request during this poll. */
  sqlite3_stmt *s=pod_query(db,waiting ?
    "SELECT " POD_COLUMNS ",EXISTS(SELECT 1 FROM podcast_requests WHERE id=?1 AND mode=2 AND owner=?2)"
    " FROM podcast_files WHERE id=?1" : "SELECT " POD_COLUMNS " FROM podcast_files WHERE id=?1",id);
  int step=s && (!waiting || sqlite3_bind_text(s,2,pod_process(),-1,SQLITE_STATIC)==SQLITE_OK) ?
    sqlite3_step(s) : SQLITE_ERROR;
  int result=step==SQLITE_ROW ? pod_file_row(s,f) ? 1 : -1 : step==SQLITE_DONE ? 0 : -1;
  if (waiting) *waiting=result==1 && sqlite3_column_int(s,16);
  sqlite3_finalize(s);
  return result;
}

static int pod_file(RFStore *db,const char *id,PodFile *f)
{
  return pod_file_poll(db,id,f,NULL);
}

static int pod_save(RFStore *db,const PodFile *f)
{
  return pod_sql(db,"INSERT OR REPLACE INTO podcast_files(" POD_COLUMNS ")"
    " VALUES(%Q,%Q,%Q,%Q,%lld,%lld,%Q,%Q,%Q,%lld,%d,%d,%d,%d,%d,%Q)",
    f->id,f->ref,f->version,f->mime,(long long)f->bytes,(long long)f->received,f->state,f->error,f->hash,
    (long long)f->retry,f->attempt,f->mode,f->memory,f->temporary,f->was_active,f->verified);
}

static int pod_pin_write(RFStore *db,const char *id)
{
  char token[37]={0}; PodEpisode p={0};
  if (*id) {
    if (pod_episode(db,id,&p)!=1) return 0;
    uuid(token);
  }
  /* A repeated request for the current playback must not replace its pin.
   * An intervening release always clears the token. A fresh historical pin
   * cannot reserve an expired retained file before requesting new audio. */
  const char *owner=pod_process();
  return pod_sql(db,"UPDATE podcast_control SET token=CASE WHEN id=%Q AND owner=%Q AND ref=%Q"
    " THEN token ELSE %Q END,retained=CASE WHEN id=%Q AND owner=%Q AND ref=%Q"
    " THEN retained ELSE %d END,id=%Q,owner=%Q,ref=%Q WHERE singleton=1",
    id,owner,p.ref,token,id,owner,p.ref,pod_retained(&p,pod_now()),id,owner,p.ref) && sqlite3_changes(db->db)==1;
}

void rf_podcast_pin(RFStore *db,const char *id)
{
  if (db && db->db && id && (!*id || pod_key(id))) (void)pod_pin_write(db,id);
}

int rf_podcast_request(RFStore *db,const char *id,int play)
{
  if (!db || !db->db || !pod_key(id) || (play!=0 && play!=1)) return 0;
  /* The cache worker owns the mailbox. If it isn't open yet, fail the
   * prepare instead of taking a foreground writer slot just to find out. */
  sqlite3_stmt *s=pod_query(db,"INSERT INTO podcast_requests SELECT ?1,?2,?3 FROM rec_podcasts"
    " WHERE stage=0 AND id=?1 AND length(ref)=64 AND ((SELECT count(*) FROM podcast_requests)<64 OR"
    " EXISTS(SELECT 1 FROM podcast_requests WHERE id=?1)) ON CONFLICT(id) DO UPDATE SET"
    " mode=CASE WHEN owner=excluded.owner THEN max(mode,excluded.mode) ELSE excluded.mode END,owner=excluded.owner",id);
  int begun=s && sqlite3_bind_int(s,2,play ? POD_PLAY : POD_DOWNLOAD)==SQLITE_OK &&
    sqlite3_bind_text(s,3,pod_process(),-1,SQLITE_STATIC)==SQLITE_OK && rf_store_begin(db)==SQLITE_OK;
  int ok=begun && sqlite3_step(s)==SQLITE_DONE && sqlite3_changes(db->db)==1;
  sqlite3_finalize(s);
  if (!begun) return 0;
  if (ok && play) ok=pod_pin_write(db,id);
  if (ok && rf_store_commit(db)==SQLITE_OK) return 1;
  (void)rf_store_rollback(db);
  return 0;
}

int rf_podcast_copy(RFStore *db,const char *id,RFMediaCopy *out)
{
  if (!db || !db->db || !out || !pod_key(id)) return -1;
  PodFile f={0}; PodEpisode p={0}; PodPin pin={0};
  int metadata=pod_episode(db,id,&p);
  if (metadata<0 || !pod_pin_read(db,&pin)) return 0;
  int selected=!strcmp(pin.id,id);
  if (selected && (!metadata || strcmp(pin.ref,p.ref) || (pin.retained && !p.active))) return -1;
  int waiting=0;
  if (!metadata || pod_file_poll(db,id,&f,&waiting)!=1 || strcmp(f.ref,p.ref)) return 0;
  if (selected && !strcmp(f.state,"retired") && !strcmp(f.verified,pin.token)) return -1;
  if (!strcmp(f.state,"failed")) return waiting ? 0 : -1;
  if (strcmp(f.verified,pod_process()) || !pod_has_copy(&f) || f.received!=f.bytes) return 0;
  if (!strcmp(f.state,"ready") && pod_retained(&p,pod_now())) { *out=pod_copy(&f); return 1; }
  if ((!strcmp(f.state,"stream") || !strcmp(f.state,"temporary")) && (!f.was_active || p.active) &&
      pod_pinned(&pin,&f)) { *out=pod_copy(&f); return 1; }
  return 0;
}

int rf_podcast_setting(RFStore *db,const char *key,int value)
{
  if (!db || !db->db || !key) return 0;
  if (!strcmp(key,"allow_other") && (value==0 || value==1))
    return pod_sql(db,"UPDATE podcast_settings SET allow_other=%d WHERE singleton=1",value);
  if (!strcmp(key,"persist") && value==1)
    return pod_sql(db,"UPDATE podcast_control SET persist=1 WHERE singleton=1");
  return 0;
}