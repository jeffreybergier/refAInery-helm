// @relation(RF-SW-HELM-POD-002, RF-SW-REC-POD-002, scope=range_start, role=Implementation)
#include <stdarg.h>
#include <sys/time.h>
#include "podcast_cache.h"
#include "podcast_wire.inc"
#include "podcast_cache_rows.inc"

#define POD_RESERVE (64u*1024u*1024u) /* Leave quota for SQLite, notes and durable outbox. */
#define POD_SWEEP 12
#define POD_PENDING_POLLS 120

typedef struct {
  PodPin pin;
  PodSession session;
  char sweep[65],checked_id[65],checked_version[65];
  uint64_t checked_at;
  int changed, schema, indexed, verify;
  uint32_t meter_at,sweep_at,verify_at;
  int64_t available;
  int wifi,allow_other;
} PodCache;

static RFMediaResult pod_erase(RFMediaDisk *disk,const PodFile *f)
{
  if (!pod_has_copy(f)) return RF_MEDIA_OK;
  RFMediaCopy c=pod_copy(f);
  RFMediaResult r=rf_media_disk_remove(disk,&c);
  if (r==RF_MEDIA_OK || r==RF_MEDIA_MISSING) r=rf_media_disk_discard(disk,&c);
  return r==RF_MEDIA_MISSING ? RF_MEDIA_OK : r;
}

static int pod_save_change(PodCache *cache,RFStore *db,const PodFile *f)
{
  int ok=pod_save(db,f);
  cache->changed|=ok;
  return ok;
}

static int pod_forget(PodCache *cache,RFMediaLane *lane,const PodFile *f)
{
  if (pod_erase(lane->disk,f)!=RF_MEDIA_OK) return 0;
  if (!strcmp(cache->checked_id,f->id)) *cache->checked_id=0;
  int ok=pod_sql(&lane->db,"DELETE FROM podcast_files WHERE id=%Q",f->id);
  cache->changed|=ok;
  return ok;
}

static int pod_complete(const PodFile *f)
{
  return !strcmp(f->state,"ready") || !strcmp(f->state,"stream") || !strcmp(f->state,"temporary");
}

static int pod_live(const PodCache *cache,const PodFile *f,const PodEpisode *p,int64_t now)
{
  if (strcmp(f->ref,p->ref) || !strcmp(f->state,"retired")) return 0;
  int play=f->mode==POD_PLAY && pod_pinned(&cache->pin,f) && (!f->was_active || p->active);
  if (f->temporary || f->memory) return play;
  return pod_retained(p,now) || play;
}

static int pod_hold(const PodCache *cache,const PodFile *f)
{
  if (!pod_pinned(&cache->pin,f)) return 0;
  if (!strcmp(f->state,"retired")) return !strcmp(f->verified,cache->pin.token);
  return pod_complete(f) && (cache->pin.retained || f->temporary || f->memory);
}

/* Recheck policy at selection, chunk boundaries and publication. An
 * unrestricted build needs neither a network probe nor a preference read. */
static int pod_network_policy(PodCache *cache,RFStore *db,int probe)
{
#ifdef RF_UNRESTRICTED_DOWNLOADS
  (void)db; (void)probe;
  cache->wifi=-1;
  cache->allow_other=1;
#else
  sqlite3_stmt *s=pod_query(db,"SELECT allow_other FROM podcast_settings WHERE singleton=1",NULL);
  if (!s || sqlite3_step(s)!=SQLITE_ROW) { sqlite3_finalize(s); return 0; }
  cache->allow_other=sqlite3_column_int(s,0);
  sqlite3_finalize(s);
  if (probe) {
    cache->wifi=rf_podcast_wifi();
    if (cache->wifi!=0 && cache->wifi!=1) cache->wifi=-1;
  }
#endif
  return 1;
}

static int pod_can_transfer(const PodCache *cache,const PodFile *f,const PodEpisode *p,int64_t now)
{
  if (!pod_live(cache,f,p,now)) return 0;
  if (f->mode==POD_PLAY) return pod_pinned(&cache->pin,f);
  if (f->mode==POD_DOWNLOAD) return pod_retained(p,now);
  return p->eligible && (cache->wifi==1 || cache->allow_other);
}

static void pod_reset(PodFile *f)
{
  *f->version=*f->mime=*f->hash=*f->verified=0;
  f->bytes=f->received=0;
}

static void pod_mark(PodCache *cache,RFStore *db,PodFile *f,RFMediaResult result,int64_t now)
{
  if (result==RF_MEDIA_PENDING && f->attempt>=POD_PENDING_POLLS) result=RF_MEDIA_UNSUPPORTED;
  const char *message;
  switch (result) {
    case RF_MEDIA_PENDING: message="Waiting for REC audio"; break;
    case RF_MEDIA_OFFLINE: message="Audio is not available offline"; break;
    case RF_MEDIA_DENIED: message="Podcast access denied"; break;
    case RF_MEDIA_SPACE: message="Not enough device storage for audio"; break;
    case RF_MEDIA_MISSING: message="Audio unavailable from REC"; break;
    case RF_MEDIA_CORRUPT: message="Audio verification failed"; break;
    case RF_MEDIA_STALE: message="Audio version changed"; break;
    case RF_MEDIA_UNSUPPORTED: message="REC audio is temporarily unavailable"; break;
    default: message="Podcast transfer failed"; break;
  }
  int64_t delay=result==RF_MEDIA_PENDING ? 1000 : (1000LL<<(f->attempt<5 ? f->attempt : 5));
  if (f->attempt<POD_PENDING_POLLS) ++f->attempt;
  f->retry=result==RF_MEDIA_CORRUPT || result==RF_MEDIA_INVALID ? -1 : now+delay;
  strcpy(f->state,result==RF_MEDIA_PENDING || result==RF_MEDIA_STALE ? "pending" : "failed");
  strcpy(f->error,message);
  *f->verified=0;
  (void)pod_save_change(cache,db,f);
}

static RFMediaResult pod_invalidate(PodCache *cache,RFMediaLane *lane,const RFMediaCopy *copy,RFMediaResult reason)
{
  PodFile f={0};
  if (pod_file(&lane->db,copy->item.id,&f)!=1 || !pod_has_copy(&f)) return RF_MEDIA_OK;
  RFMediaCopy current=pod_copy(&f);
  if (strcmp(current.representation.scope,copy->representation.scope) ||
      strcmp(current.representation.id,copy->representation.id) || strcmp(current.revision,copy->revision) ||
      strcmp(current.mime,copy->mime) || current.bytes!=copy->bytes) return RF_MEDIA_OK;
  RFMediaResult r=pod_erase(lane->disk,&f);
  if (r==RF_MEDIA_OK) pod_reset(&f);
  *cache->checked_id=0;
  pod_mark(cache,&lane->db,&f,reason,pod_now());
  return r;
}

static void pod_ready(PodCache *cache,RFStore *db,PodFile *f)
{
  strcpy(f->state,f->memory ? "stream" : f->temporary ? "temporary" : "ready");
  strcpy(f->verified,pod_process());
  *f->error=0;
  f->retry=f->attempt=0;
  if (!f->memory && !f->temporary) f->mode=POD_AUTO;
  (void)pod_save_change(cache,db,f);
}

static int pod_stream(PodCache *,RFMediaLane *,PodFile *,uint64_t,int64_t);

static int pod_refresh(PodCache *cache,RFMediaLane *lane,PodFile *f)
{
  RFStore *db=&lane->db;
  PodEpisode p={0}; PodPin pin={0};
  if (lane->cancelled(lane->context) || pod_episode(db,f->id,&p)!=1 || !pod_pin_read(db,&pin)) return 0;
  cache->pin=pin;
  if (f->mode==POD_AUTO && !pod_network_policy(cache,db,1)) return 0;
  int64_t now=pod_now();
  if (!pod_can_transfer(cache,f,&p,now)) return 0;
  if (f->mode==POD_PLAY && !pod_retained(&p,now)) f->temporary=1;
  return 1;
}

static void pod_finish(PodCache *cache,RFMediaLane *lane,PodFile *f,int64_t now)
{
  if (strcmp(f->hash,f->version) || !pod_refresh(cache,lane,f)) return;
  RFMediaCopy c=pod_copy(f);
  RFMediaResult r=rf_media_disk_commit(lane->disk,&c);
  if (r==RF_MEDIA_OK) {
    /* Commit can block in the disk adapter. This last check is immediately
     * before exposure to the UI, not merely before writing the last chunk. */
    if (pod_refresh(cache,lane,f)) pod_ready(cache,&lane->db,f);
  } else if ((r==RF_MEDIA_SPACE || r==RF_MEDIA_UNSUPPORTED) && !f->memory) {
    (void)pod_stream(cache,lane,f,f->bytes,now);
  } else pod_mark(cache,&lane->db,f,r,now);
}

static int pod_stat(PodCache *cache,RFMediaLane *lane,PodFile *f,int64_t now)
{
  if (!pod_has_copy(f)) return 1;
  RFMediaCopy copy=pod_copy(f);
  RFMediaFileState state={0};
  RFMediaResult r=rf_media_disk_stat(lane->disk,&copy,&state);
  int complete=r==RF_MEDIA_OK && state.complete && state.bytes==f->bytes &&
    state.bytes==f->received && !strcmp(f->hash,f->version);
  if (complete) {
    if (!pod_complete(f)) {
      if (pod_refresh(cache,lane,f)) pod_ready(cache,&lane->db,f);
    } else if (strcmp(f->verified,pod_process())) pod_ready(cache,&lane->db,f);
    return 1;
  }
  int partial=r==RF_MEDIA_OK && !state.complete && state.bytes==f->received &&
    f->received<=f->bytes && (!f->received || pod_key(f->hash)) &&
    (f->received==f->bytes ? !strcmp(f->hash,f->version) : f->received%POD_CHUNK==0);
  if (partial) return 1;
  if (r==RF_MEDIA_BUSY || r==RF_MEDIA_IO || r==RF_MEDIA_NOMEM) {
    if (*f->verified) { *f->verified=0; (void)pod_save_change(cache,&lane->db,f); }
    return 0;
  }
  /* A torn checkpoint/append, stale memory entry or evicted OPFS entry must
   * never be resumed from its claimed length. Durable identity is kept until
   * the exact old copy has been removed. */
  if (r!=RF_MEDIA_MISSING || f->received) {
    if (pod_erase(lane->disk,f)!=RF_MEDIA_OK) return 0;
    pod_reset(f);
    strcpy(f->state,"pending"); *f->error=0; f->retry=now; f->attempt=0;
    return pod_save_change(cache,&lane->db,f);
  }
  return 1; /* descriptor persisted before the first append */
}

static void pod_sweep(PodCache *cache,RFMediaLane *lane,int64_t now)
{
  char ids[POD_SWEEP][65]; size_t n=0;
  sqlite3_stmt *s=pod_query(&lane->db,"SELECT id FROM podcast_files WHERE id>?1 ORDER BY id LIMIT 12",cache->sweep);
  while (s && n<POD_SWEEP && sqlite3_step(s)==SQLITE_ROW) {
    if (pod_take_text(s,0,cache->sweep,sizeof cache->sweep)) strcpy(ids[n++],cache->sweep);
    else { *cache->sweep=0; break; }
  }
  sqlite3_finalize(s);
  if (n<POD_SWEEP) *cache->sweep=0;
  for (size_t i=0;i<n;++i) {
    PodFile f={0}; PodEpisode p={0};
    if (pod_file(&lane->db,ids[i],&f)!=1 || pod_episode(&lane->db,f.id,&p)<0) continue;
    if (!pod_live(cache,&f,&p,now)) {
      if (pod_hold(cache,&f)) {
        if (strcmp(f.state,"retired")) {
          strcpy(f.state,"retired"); strcpy(f.verified,cache->pin.token);
          (void)pod_save_change(cache,&lane->db,&f);
        }
      } else if (strcmp(f.ref,p.ref) || f.mode!=POD_DOWNLOAD || f.bytes || strcmp(f.state,"failed"))
        (void)pod_forget(cache,lane,&f);
    } else if (f.mode==POD_PLAY && !pod_pinned(&cache->pin,&f)) {
      f.mode=POD_AUTO;
      if (!pod_complete(&f)) { f.retry=0; f.attempt=0; }
      (void)pod_save_change(cache,&lane->db,&f);
    } else if (cache->verify && (pod_complete(&f) || (f.bytes && f.received==f.bytes))) {
      (void)pod_stat(cache,lane,&f,now);
    }
  }
}

static void pod_meter(PodCache *cache,RFMediaLane *lane)
{
  RFStore *db=&lane->db;
  cache->available=rf_podcast_available(lane->disk);
  if (cache->available<0) cache->available=-1;
  int request=pod_sql(db,"UPDATE podcast_control SET persist=0 WHERE singleton=1 AND persist=1") && sqlite3_changes(db->db);
  int persisted=rf_podcast_persist(!!request);
  if (persisted!=0 && persisted!=1) persisted=-1;
  const char *issue=cache->available<0 ? "Storage availability could not be verified" :
    cache->available<POD_RESERVE ? "Storage is low; device downloads are paused" : "";
  if (pod_sql(db,"UPDATE podcast_settings SET wifi=%d,available=%lld,"
      "usage=(SELECT coalesce(sum(received),0) FROM podcast_files WHERE memory=0),persisted=%d,error=%Q"
      " WHERE singleton=1 AND (wifi<>%d OR available<>%lld OR usage<>"
      "(SELECT coalesce(sum(received),0) FROM podcast_files WHERE memory=0) OR persisted<>%d OR error<>%Q)",
      cache->wifi,(long long)cache->available,persisted,issue,cache->wifi,
      (long long)cache->available,persisted,issue)) cache->changed|=!!sqlite3_changes(db->db);
}

static void pod_admit(PodCache *cache,RFMediaLane *lane,int64_t now)
{
  RFStore *db=&lane->db;
  sqlite3_stmt *s=pod_query(db,"SELECT id,mode,owner FROM podcast_requests ORDER BY mode DESC,rowid LIMIT 1",NULL);
  if (!s || sqlite3_step(s)!=SQLITE_ROW) { sqlite3_finalize(s); return; }
  char id[65]={0},owner[37]={0};
  int mode=sqlite3_column_int(s,1);
  int valid=pod_take_text(s,0,id,sizeof id) && pod_key(id) && pod_take_text(s,2,owner,sizeof owner);
  sqlite3_finalize(s);
  if (!valid) return;
  PodFile f={0}; PodEpisode p={0};
  int present=pod_file(db,id,&f), meta=pod_episode(db,id,&p);
  if (present<0 || meta<0) return;
  if (mode==POD_PLAY) {
    /* A play request and its pin are posted together. The tick's earlier pin
     * snapshot may predate the request, so check it again before consuming. */
    PodPin pin={0};
    if (!pod_pin_read(db,&pin)) return;
    cache->pin=pin;
    if (strcmp(owner,pod_process()) || strcmp(pin.id,id) || strcmp(pin.ref,p.ref)) meta=0;
  }
  if (meta && present && !pod_live(cache,&f,&p,now)) {
    if (pod_hold(cache,&f)) return;
    if (!pod_forget(cache,lane,&f)) return;
    present=0;
  }
  if (meta && (!present || !pod_complete(&f))) {
    if (!present) {
      f=(PodFile){.was_active=p.active};
      strcpy(f.id,id); strcpy(f.ref,p.ref);
    }
    f.mode=mode>f.mode ? mode : f.mode;
    if (mode==POD_PLAY && !pod_retained(&p,now)) f.temporary=1;
    f.retry=f.attempt=0;
    strcpy(f.state,"pending"); *f.error=0;
    if (mode==POD_DOWNLOAD && !pod_retained(&p,now)) {
      strcpy(f.state,"failed"); strcpy(f.error,"Audio is not retained by REC; try Play");
    }
    if (!pod_save_change(cache,db,&f)) return;
  }
  (void)pod_sql(db,"DELETE FROM podcast_requests WHERE id=%Q AND mode=%d AND owner=%Q",id,mode,owner);
}

/* Ready rows are not repeatedly selected. A backed-off job never blocks the
 * next due episode. The partial eligible index avoids walking the archive on
 * every idle pass; existing explicit downloads also work during read grace. */
static int pod_candidate(sqlite3_stmt *s,int parameter,int64_t now,char id[65])
{
  if (!s) return 0;
  sqlite3_bind_int64(s,parameter,now);
  int ok=sqlite3_step(s)==SQLITE_ROW && pod_take_text(s,0,id,65) && pod_key(id);
  sqlite3_finalize(s);
  return ok;
}

static int pod_next(PodCache *cache,RFStore *db,int64_t now,PodFile *f,PodEpisode *p)
{
  char id[65];
  sqlite3_stmt *s=pod_query(db,"SELECT f.id" POD_META "JOIN podcast_files f ON f.id=p.id AND f.ref=p.ref "
    "WHERE p.stage=0 AND f.mode>0 AND f.state IN ('pending','failed') AND f.retry>=0 AND (f.retry<=?2 OR f.retry>?2+60000) AND"
    " ((f.mode=2 AND f.id=?1) OR (f.mode=1 AND h.active=1 AND (" POD_ELIGIBLE " OR p.expires>?2)))"
    " ORDER BY f.mode DESC,f.id LIMIT 1",cache->pin.id);
  if (!pod_candidate(s,2,now,id)) {
    if ((cache->wifi!=1 && !cache->allow_other) || cache->available<POD_RESERVE) return 0;
    s=pod_query(db,"SELECT p.id" POD_META "LEFT JOIN podcast_files f ON f.id=p.id "
      "WHERE p.stage=0 AND p.eligible=1 AND i.read=0 AND h.active=1 AND length(p.ref)=64 AND"
      " (f.id IS NULL OR (f.ref=p.ref AND f.mode=0 AND f.state IN ('pending','failed') AND f.retry>=0 AND (f.retry<=?1 OR f.retry>?1+60000)))"
      " ORDER BY p.id LIMIT 1",NULL);
    if (!pod_candidate(s,1,now,id)) return 0;
  }
  if (pod_episode(db,id,p)!=1) return 0;
  int have=pod_file(db,id,f);
  if (have<0) return 0;
  if (!have) {
    *f=(PodFile){.was_active=p->active};
    strcpy(f->id,id); strcpy(f->ref,p->ref); strcpy(f->state,"pending");
  }
  return pod_can_transfer(cache,f,p,now);
}

static int pod_space(RFMediaLane *lane,uint64_t left)
{
  int64_t free=rf_podcast_available(lane->disk);
  return free>=0 && (uint64_t)free>=POD_RESERVE+left;
}

static int pod_stream(PodCache *cache,RFMediaLane *lane,PodFile *f,uint64_t total,int64_t now)
{
  if (f->mode!=POD_PLAY || total>POD_STREAM_MAX) { pod_mark(cache,&lane->db,f,RF_MEDIA_SPACE,now); return 0; }
  if (pod_erase(lane->disk,f)!=RF_MEDIA_OK) { pod_mark(cache,&lane->db,f,RF_MEDIA_IO,now); return 0; }
  if (!strcmp(cache->checked_id,f->id)) *cache->checked_id=0;
  pod_reset(f);
  f->memory=f->temporary=1;
  return pod_save_change(cache,&lane->db,f);
}

static void pod_step(PodCache *cache,RFMediaLane *lane,PodFile *f,int64_t now,int *rejected)
{
  RFStore *db=&lane->db;
  int use_play=f->mode==POD_PLAY;
  if (pod_has_copy(f) && (strcmp(cache->checked_id,f->id) || strcmp(cache->checked_version,f->version) ||
      cache->checked_at!=f->received) && !pod_stat(cache,lane,f,now)) return;
  if (pod_complete(f)) return;
  if (f->bytes && f->received==f->bytes) { pod_finish(cache,lane,f,now); return; }
  if (!f->memory && !pod_space(lane,f->bytes-f->received) &&
      !pod_stream(cache,lane,f,f->bytes,now)) return;
  if (lane->cancelled(lane->context)) return;
  PodChunk *chunk=malloc(sizeof *chunk);
  if (!chunk) { pod_mark(cache,db,f,RF_MEDIA_NOMEM,now); return; }
  if (use_play && !*cache->session.token) {
    uuid(cache->session.token);
    strcpy(cache->session.id,f->id); strcpy(cache->session.ref,f->ref);
  }
  RFMediaResult r=pod_chunk(lane,f->id,f->ref,f->version,f->received,use_play ? &cache->session : NULL,chunk,rejected);
  /* A reply is not authority to publish. Re-read the staged-out committed
   * view, device network policy and originating pin before touching bytes. */
  now=pod_now();
  if (!pod_refresh(cache,lane,f)) goto done;
  if (r==RF_MEDIA_OK && f->bytes && (f->bytes!=chunk->total || strcmp(f->mime,chunk->mime))) r=RF_MEDIA_STALE;
  if (r!=RF_MEDIA_OK) {
    if (r==RF_MEDIA_STALE || (r==RF_MEDIA_INVALID && f->received)) {
      if (pod_erase(lane->disk,f)!=RF_MEDIA_OK) goto done;
      pod_reset(f); r=RF_MEDIA_STALE;
    }
    pod_mark(cache,db,f,r,now);
    goto done;
  }
  if (f->memory && chunk->total>POD_STREAM_MAX) { pod_mark(cache,db,f,RF_MEDIA_SPACE,now); goto done; }
  if (!f->memory && !pod_space(lane,chunk->total-f->received)) {
    uint64_t offset=f->received;
    if (!pod_stream(cache,lane,f,chunk->total,now) || offset) goto done;
  }
  if (!f->bytes) {
    f->bytes=chunk->total;
    strcpy(f->version,chunk->version); strcpy(f->mime,chunk->mime);
    if (!pod_save_change(cache,db,f)) goto done; /* durable cleanup identity before appending */
  }
  char checksum[65]; strcpy(checksum,f->hash);
  int final=f->received+chunk->size==f->bytes;
  pod_hash(checksum,chunk->data,chunk->size,f->received,final);
  if (final && strcmp(checksum,f->version)) {
    if (pod_erase(lane->disk,f)==RF_MEDIA_OK) pod_reset(f);
    pod_mark(cache,db,f,RF_MEDIA_CORRUPT,now);
    goto done;
  }
  RFMediaCopy c=pod_copy(f);
  r=rf_media_disk_write(lane->disk,&c,f->received,chunk->data,chunk->size);
  if (r!=RF_MEDIA_OK) {
    if ((r==RF_MEDIA_SPACE || r==RF_MEDIA_UNSUPPORTED) && !f->memory)
      (void)pod_stream(cache,lane,f,f->bytes,now);
    else pod_mark(cache,db,f,r,now);
    *cache->checked_id=0;
    goto done;
  }
  f->received+=chunk->size;
  strcpy(f->hash,checksum);
  strcpy(f->state,"pending"); *f->error=0; f->retry=f->attempt=0;
  if (pod_save_change(cache,db,f)) {
    strcpy(cache->checked_id,f->id); strcpy(cache->checked_version,f->version); cache->checked_at=f->received;
    if (final) pod_finish(cache,lane,f,pod_now());
  }
done:
  free(chunk);
}

static int pod_tick(PodCache *cache,RFMediaLane *lane,int active,int network_turn,int reset,int *rejected)
{
  RFStore *db=&lane->db;
  if (!cache->schema && !(cache->schema=pod_schema(db))) return 0;
  if (!pod_pin_read(db,&cache->pin)) return 0;
  uint32_t ticks=SDL_GetTicks();
  int64_t now=pod_now();
  if (!now) return 0;
  cache->changed=0;
  if (reset) {
    *cache->sweep=*cache->checked_id=0;
    cache->meter_at=cache->sweep_at=cache->verify_at=ticks;
  }
  if (due(ticks,cache->sweep_at)) {
    if (!*cache->sweep) cache->verify=due(ticks,cache->verify_at);
    pod_sweep(cache,lane,now);
    if (!*cache->sweep && cache->verify) cache->verify_at=ticks+5000u;
    cache->sweep_at=ticks+(*cache->sweep ? 0u : 250u);
  }
  pod_admit(cache,lane,now);
  int meter=active && due(ticks,cache->meter_at);
  if (!pod_network_policy(cache,db,meter)) return cache->changed;
  if (meter) {
    if (!cache->indexed) cache->indexed=pod_sql(db,"CREATE INDEX IF NOT EXISTS podcast_eligible ON "
      "rec_podcasts(stage,id) WHERE eligible=1");
    pod_meter(cache,lane);
    cache->meter_at=ticks+1000u;
  }
  /* REC audio can be configured independently of video. With no catalog
   * snapshot the authenticated podcast endpoint still decides admission. */
  if (lane->access==RF_ACCESS_REJECTED) cache->session=(PodSession){0};
  else if (active && network_turn) {
    PodFile f={0}; PodEpisode p={0};
    int have=pod_next(cache,db,now,&f,&p);
    if (*cache->session.token && (!have || f.mode!=POD_PLAY || strcmp(f.id,cache->session.id) ||
        strcmp(f.ref,cache->session.ref))) {
      /* Preserve a pin while that episode waits for REC/backoff. Release once
       * complete, cancelled or obsolete; REC also expires abandoned sessions. */
      PodFile holding={0}; PodEpisode current={0};
      if (pod_file(db,cache->session.id,&holding)!=1 || pod_episode(db,holding.id,&current)!=1 ||
          strcmp(holding.ref,cache->session.ref) || !pod_can_transfer(cache,&holding,&current,now) ||
          pod_complete(&holding) || (have && f.mode==POD_PLAY)) {
        (void)pod_release(lane,&cache->session,rejected);
        cache->session=(PodSession){0};
        return 1;
      }
    }
    if (have) { pod_step(cache,lane,&f,now,rejected); return 1; }
  }
  return cache->changed;
}

static void pod_stop(PodCache *cache,RFMediaLane *lane)
{
  if (*cache->session.token && lane->access!=RF_ACCESS_REJECTED) (void)pod_release(lane,&cache->session,NULL);
  /* The app unloaded the player before stopping this worker. Clean up any
   * released temporary disk copy even if the next sweep has not run yet. */
  char after[65]={0};
  for (unsigned i=0;i<POD_SWEEP;++i) {
    sqlite3_stmt *s=pod_query(&lane->db,"SELECT id FROM podcast_files WHERE id>?1 AND"
      " (memory=1 OR temporary=1 OR state='retired') ORDER BY id LIMIT 1",after);
    int have=s && sqlite3_step(s)==SQLITE_ROW && pod_take_text(s,0,after,sizeof after);
    sqlite3_finalize(s);
    if (!have) break;
    PodFile f={0};
    if (pod_file(&lane->db,after,&f)==1) (void)pod_forget(cache,lane,&f);
  }
  (void)pod_pin_write(&lane->db,"");
}
// @relation(RF-SW-HELM-POD-002, RF-SW-REC-POD-002, scope=range_end)
