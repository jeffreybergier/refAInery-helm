#include "noc_worker.h"
#include "noc_assets.h"
#include "noc_outbox.h"
#include "noc_media.h"
#include "image_pipeline.h"
#include "noc_media_path.h"
#include "noc_transport.h"
#include "noc_platform.h"
#include "parts.h"

#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum { IMAGE_SYNC, IMAGE_LOCAL, IMAGE_READING, IMAGE_FETCHING };
typedef struct {
  char thread[RF_ID_SIZE], event[512];
  int part, state, speculative;
  Uint32 queued;
} RFImageJob;
typedef struct {
  char thread[RF_ID_SIZE], event[512];
  int part;
  unsigned char *rgba;
  int w, h;
  int64_t photo_source;
  RFPhotoTiming timing;
} RFImageResult;

struct RFNocWorker {
  RFNocProfile profile;
  RFRoute link;
  unsigned link_generation;
  int link_pending, link_result;
  char selected[RF_ID_SIZE];
  SDL_mutex *lock;
  SDL_sem *startup_wake;
  SDL_Thread *thread;
  SDL_atomic_t stop, revision, photo_revision, pack_revision, refresh, bunk_revoked;
  RFSyncStatus sync;
  Uint32 wake_event;
  RFModule module;
  /* Single in-flight action slot; the UI enqueues and the worker executes. */
  RFMailQuery mail;
  RFMailJob *mail_job;
  SDL_atomic_t mail_revision, mail_refresh;
  char a_kind[16], a_path[RF_ID_SIZE], a_body[2048], outcome[96];
  int a_pending, a_running;
  /* Only bodyless FLOOR receipts can wait behind the action slot. Keep
   * their original key and cursor; never replay against a newer selection. */
  char receipts[32][192];
  size_t receipt_head, receipt_count;
  int receipt_failed;
  RFNocReport report, staging; /* staging is worker-only, off the small WASM stack */
  /* Allow a visible chat window alongside outstanding network requests. */
  SDL_Thread *photo_thread;
  SDL_cond *photo_wake;
  RFImageJob m_req[32];
  RFImageResult m_ready[4];
  int m_req_n, m_ready_n;
};

static void session_lost(void *context);

int rf_noc_worker_config(RFNocWorker **out, const char *prefs, char *db, size_t size)
{
  RFNocProfile profile = {0};
  int status = rf_noc_profile_load(&profile, prefs);
  if (status > 0) {
    size_t length = strlen(profile.db) + 1;
    RFNocWorker *w = length <= size ? calloc(1, sizeof *w) : NULL;
    if (w && (w->lock = SDL_CreateMutex()) && (w->startup_wake = SDL_CreateSemaphore(0))) {
      w->profile = profile;
      if (rf_noc_bunk_eligible(w)) w->profile.session_watch=(RFNocAuthWatch){session_lost,w};
      memcpy(db, profile.db, length);
      *out = w;
    } else {
      if (w && w->lock) SDL_DestroyMutex(w->lock);
      free(w);
      status = -1;
    }
  }
  rf_noc_profile_clear(&profile);
  return status;
}

const RFNocProfile *rf_noc_worker_profile(const RFNocWorker *w)
{ return w ? &w->profile : NULL; }

/* Publish state first, then wake the UI. The event carries no owned data. */
static void wake_ui(RFNocWorker *w)
{
  SDL_Event event = { .type = w->wake_event };
  (void)SDL_PushEvent(&event);
}

#include "photo_worker.inc"

static void publish_revision(void *context)
{
  RFNocWorker *w = context;
  SDL_AtomicIncRef(&w->photo_revision);
  SDL_AtomicIncRef(&w->revision);
  wake_ui(w);
}

/* Assemble the worker's LINE pack preview fetch path. The event carries
 * "pack:<pack>/<asset>" (parts.h) and the fetch targets the NOC pack-media
 * route, which serves the asset's raw image bytes; the part index is
 * irrelevant here. The pack id is not NUL-terminated inside the event, so it
 * is copied into a bounded buffer (store pack ids fit RF_PACK_ID_SIZE).
 * Malformed events and oversized pack ids fail like truncation. */
static size_t rf_pack_media_path(char *out, size_t cap, const char *thread,
                                 const char *event)
{
  size_t plen;
  const char *asset;
  if (rf_pack_media_event_parse(event, &plen, &asset)) return 0;
  if (!plen || plen >= RF_PACK_ID_SIZE) return 0;
  char pack[RF_PACK_ID_SIZE];
  memcpy(pack, event + sizeof RF_PACK_MEDIA_PREFIX - 1, plen);
  pack[plen] = 0;
  size_t n = (size_t)snprintf(out, cap, "/api/mess/line-packs/media?id=");
  if (n >= cap) return 0;
  if (!rf_media_encode_key(out, cap, &n, thread)) return 0;
  n += (size_t)snprintf(out + n, cap - n, "&pack=");
  if (n >= cap) return 0;
  if (!rf_media_encode_key(out, cap, &n, pack)) return 0;
  n += (size_t)snprintf(out + n, cap - n, "&asset=");
  if (n >= cap) return 0;
  return rf_media_encode_key(out, cap, &n, asset) ? n : 0;
}

/* Assemble the worker's artwork fetch path. Each encoded segment must
 * advance the cursor: appending &part= at a stale offset after the event
 * would clobber the event id and NOC would refuse the request with 400.
 * LINE pack previews ride the same entry point under the "pack:" event
 * prefix (parts.h); message events are Matrix ids and never start with it,
 * so the message-media path is untouched. Returns the path length, or 0
 * when the buffer is too small or the event is malformed; the output stays
 * NUL-terminated either way. */
size_t rf_media_request_path(char *out, size_t cap, const char *thread,
                             const char *event, int part)
{
  if (!cap) return 0;
  out[cap - 1] = 0;
  if (!strncmp(event,"rec:",4)) {
    const char *hex="0123456789abcdef";
    if (strlen(thread)!=64 || strspn(thread,hex)!=64 || part!=-1 || strlen(event+4)!=129 ||
        strspn(event+4,hex)!=64 || event[68]!=':' || strspn(event+69,hex)!=64) return 0;
    int n=snprintf(out,cap,"/api/rec/media?id=%s&ref=%.64s&asset=%s&format=doc-v1",thread,event+4,event+69);
    return n>0 && (size_t)n<cap ? (size_t)n : 0;
  }
  // @relation(RF-SW-HELM-POD-001, scope=range_start, role=Implementation)
  if (!strncmp(event,"podart:",7)) {
    if (part!=-1 || !rf_rec_id(thread) || !rf_rec_id(event+7)) return 0;
    int n=snprintf(out,cap,"/api/rec/media?id=%s&asset=%s",thread,event+7);
    return n>0 && (size_t)n<cap ? (size_t)n : 0;
  }
  // @relation(RF-SW-HELM-POD-001, scope=range_end)
  size_t n = rf_pack_media_event_is(event) ? rf_pack_media_path(out, cap, thread, event) :
    rf_media_path(out, cap, thread, event, part) ? strlen(out) : 0;
  static const char suffix[] = "&rendition=helm-v1";
  if (!n || sizeof suffix > cap - n) return 0;
  memcpy(out + n, suffix, sizeof suffix);
  return n + sizeof suffix - 1;
}

/* Legacy migration validates without replacing the original payload. */
static int displayable(const char *bytes, size_t length)
{
  unsigned char *rgba = NULL;
  int width, height;
  int ok = rf_media_decode((const unsigned char *)bytes, length, RF_DECODE_BYTES / 4,
                           &rgba, &width, &height);
  free(rgba);
  return ok;
}

/* One acquisition for idle queue heads and promoted UI requests. Never
 * hand transient network pixels to the renderer. The sync thread owns
 * transfer, validation and commit; the local reader can run independently. */
static int image_grant(RFStore *db,const RFAsset *key)
{
  if (!strncmp(key->event,"podart:",7)) return podcast_allowed(db,key->room,key->event);
  if (!strncmp(key->event,"rec:",4)) {
    if (strlen(key->event)!=133) return 0;
    char ref[65]; memcpy(ref,key->event+4,64); ref[64]=0;
    return rf_rec_asset(db,key->room,ref,key->event+69);
  }
  return 1;
}

// @relation(RF-SW-HELM-IMG-001, scope=line, role=Implementation)
static int sync_image(const RFNoc *noc,RFStore *db,RFAsset *key,int64_t source,int64_t now)
{
  int64_t due=0;
  int listed=rf_art_due(db,key,&due);
  int rec=!strncmp(key->event,"rec:",4) || !strncmp(key->event,"podart:",7);
  if (!image_grant(db,key)) {
    if (listed) (void)rf_asset_defer(db,key,-1);
    return 0;
  }
  if (key->part==-1 && !source && !rec && !rf_pack_media_event_is(key->event)) return 0;
  if (rf_asset_share(db,key)) return rf_image_prepare(db,key);
  if (rf_image_stored(db,key)) {
    if (!key->check_cached) return 1;
    size_t n=0;
    char *bytes=rf_asset_read(db,key,0,&n);
    int valid=displayable(bytes,n);
    free(bytes);
    if (valid) return rf_asset_defer(db,key,-1);
  }
  if (due==-2 || due>now) return 0;
  if (!listed && !rf_asset_schedule(db,key->room,key->event,key->part,key->kind)) return 0;
  if (listed && due==-1 && !rf_asset_defer(db,key,0)) return 0;
  char path[4096];
  RFResponse response={0};
  int issue=0,ok=0;
  if (rf_media_request_path(path,sizeof path,key->room,key->event,key->part) &&
      rf_noc_request(noc,path,NULL,&response)) {
    issue=(int)response.status;
    if (issue==200 && image_grant(db,key)) {
      int w,h;
      unsigned char *rgba=NULL;
      issue=RF_IMAGE_DECODE;
      if (rf_media_decode((const unsigned char *)response.data,response.length,RF_DECODE_BYTES/4,&rgba,&w,&h)) {
        int64_t limit=key->kind==RF_ORIGINAL ? RF_ORIGINAL_BYTES : RF_VISUAL_BYTES;
        issue=RF_IMAGE_WRITE;
        ok=source ? save_photo_preview(db,key,&response,now,limit,source,rgba,&w,&h) :
          rf_asset_save(db,key,response.data,response.length,now,limit);
        free(rgba);
        if (ok && !source) (void)rf_image_prepare(db,key);
      }
    }
  }
  rf_noc_response_free(&response);
  if (!ok) (void)rf_asset_fail(db,key,now,issue);
  return ok;
}

/* Reading a catalog never provisions a pack. */
static int enrich(RFNocWorker *w, const RFNoc *noc, RFStore *db, int64_t now)
{
  RFAsset key;
  if (!rf_asset_next(db, now, &key)) return 0;
  int ok = 0;
  if ((!strncmp(key.event,"podart:",7) || !strncmp(key.event,"rec:",4)) &&
      (w->sync.rec.state==RF_UNAUTHORIZED || w->sync.rec_absent)) return 0;
  if (key.kind == RF_CATALOG) ok = rf_noc_packs(noc, db, key.room);
  else if (key.kind == RF_PACK) ok = rf_noc_pack_assets(noc, db, key.room, key.event);
  else {
    int64_t source=key.part==-1 && strncmp(key.event,"rec:",4) && strncmp(key.event,"podart:",7) ?
      rf_asset_photo_acquire(db,&key) : 0;
    int64_t due=0;
    return sync_image(noc,db,&key,source,now) || (rf_art_due(db,&key,&due) && (due<0 || due>now));
  }
  int account = rf_pack_scope_valid(key.room);
  /* A grouped sheet can already be visible when a legacy room manifest
   * arrives after import. Wake it just as for an account-scoped pack. */
  if (ok) {
    SDL_AtomicIncRef(&w->pack_revision);
    wake_ui(w);
  }
  /* Account catalogs carry provisioning progress; use a short cadence
   * for discovery, never one request per chat. Immutable manifests need
   * only one successful read. Failed requests yield to queued work. */
  int64_t due = key.kind == RF_CATALOG && account ? now + 30 :
    !ok ? now + 300 : key.kind == RF_CATALOG ? now + 3600 : -1;
  return rf_asset_defer(db, &key, due);
}

/* A slow poll/history page must not consume three out of four download
 * opportunities. Bound each burst by both work and elapsed time, yielding
 * between requests to the visible window, navigation and explicit actions. */
static int enrich_burst(RFNocWorker *w, const RFNoc *noc, RFStore *db,
                        RFModule module, const char *selected)
{
  Uint32 start = SDL_GetTicks();
  for (int i = 0; i < 8 && SDL_GetTicks() - start < 750; ++i) {
    if (SDL_AtomicGet(&w->stop) || SDL_AtomicGet(&w->refresh) || SDL_AtomicGet(&w->mail_refresh)) break;
    if (rf_noc_bunk_revoked(w) && !w->sync.bunk_disabled) return 0;
    SDL_LockMutex(w->lock);
    int busy = image_sync_pending(w) || w->a_pending || w->link_pending ||
      module != w->module || strcmp(selected, w->selected);
    SDL_UnlockMutex(w->lock);
    if (busy) break;
    if (!enrich(w, noc, db, time(NULL))) return 0;
  }
  return 1;
}

// @relation(RF-SW-HELM-008, scope=line, role=Implementation)
RFSyncLevel rf_sync_level(const RFSyncStatus *s)
{
  if (s->stopped || (s->floor.state <= RF_OFFLINE && s->mess.state <= RF_OFFLINE))
    return RF_SYNC_STOP;
  int bunk=s->bunk_eligible && !s->bunk_disabled;
  if (s->floor.state<0 || s->mess.state<0 || s->mail.state<0 || s->rec.state<0 ||
      (bunk && s->bunk.state<0) ||
      (s->selected && s->history.state<0) || s->unknown || s->failed || s->counts_missing)
    return RF_SYNC_WARN;
  if (s->queued || rf_chat_downloading(s) || s->rec_hydrating || (!s->rec_absent && s->rec.state==RF_CONNECTING) ||
      (bunk && s->bunk.state==RF_CONNECTING) ||
      s->refreshing || s->backfilling || s->hydrating || s->floor.state==RF_CONNECTING ||
      s->mess.state==RF_CONNECTING || s->mail.state==RF_CONNECTING ||
      (s->selected && s->history.state==RF_CONNECTING)) return RF_SYNC_BUSY;
  return RF_SYNC_OK;
}

RFSyncStatus rf_noc_status(RFNocWorker *w)
{
  if (!w) return (RFSyncStatus){ .stopped=1 };
  SDL_LockMutex(w->lock);
  RFSyncStatus status=w->sync;
  status.stopped |= !w->thread;
  status.bunk_eligible=rf_noc_bunk_eligible(w);
  if (rf_noc_bunk_revoked(w) && !status.bunk_disabled) status.bunk.state=RF_UNAUTHORIZED;
  SDL_UnlockMutex(w->lock);
  return status;
}

void rf_noc_refresh(RFNocWorker *w)
{
  if (!w) return;
  SDL_LockMutex(w->lock);
  if (w->thread && !w->sync.stopped && !w->sync.refreshing) {
    w->sync.refreshing=1;
    SDL_AtomicSet(&w->refresh,1);
  }
  SDL_UnlockMutex(w->lock);
}

static int record_poll(RFSyncRow *row, int state)
{
  int changed=row->state!=state;
  row->state=state;
  if (state==RF_CURRENT) row->success=time(NULL);
  return changed;
}

static void count_queues(RFNocWorker *w, RFStore *db)
{
  RFChatAssetCounts chat = {0};
  int chat_missing = !rf_chat_counts(db, time(NULL), &chat);
  int queued,unknown,failed;
  int missing=rf_store_outbox_counts(db,&queued,&unknown,&failed)!=SQLITE_OK;
  SDL_LockMutex(w->lock);
  RFSyncStatus *s=&w->sync;
  int changed=s->queued!=queued || s->unknown!=unknown || s->failed!=failed || s->counts_missing!=missing;
  changed |= chat_missing != s->chat_counts_missing || memcmp(&s->chat, &chat, sizeof chat) != 0;
  s->chat = chat;
  s->chat_counts_missing = chat_missing;
  s->queued=queued; s->unknown=unknown; s->failed=failed; s->counts_missing=missing;
  SDL_UnlockMutex(w->lock);
  if (changed) wake_ui(w);
}

// @relation(RF-SW-BUNK-SYNC, scope=range_start, role=Implementation)
typedef struct {
  RFNocWorker *worker;
  RFStore *store;
  int more;
  RFCivil date;
  char zone[128];
  Uint32 last;
} BunkWorker;

int rf_noc_bunk_eligible(const RFNocWorker *worker)
{
  return worker && (*worker->profile.pat || worker->profile.bunk_session);
}

int rf_noc_bunk_revoked(RFNocWorker *worker)
{
  return worker && SDL_AtomicGet(&worker->bunk_revoked);
}

enum { BUNK_VISIBLE, BUNK_HIDDEN, BUNK_PURGE };

/* Either lane can lose the session, even inside another module's transaction.
 * Hide immediately. Only the NOC worker may touch its SQLite connection. */
static void session_lost(void *context)
{
  RFNocWorker *w=context;
  if (SDL_AtomicSet(&w->bunk_revoked,BUNK_PURGE)==BUNK_VISIBLE) publish_revision(w);
}

static int bunk_purge(BunkWorker *b)
{
  if (SDL_AtomicGet(&b->worker->bunk_revoked)!=BUNK_PURGE) return 1;
  b->more=0;
  if (!sqlite3_get_autocommit(b->store->db) || !rf_bunk_invalidate(b->store)) return 0;
  SDL_AtomicSet(&b->worker->bunk_revoked,BUNK_HIDDEN);
  publish_revision(b->worker);
  return 1;
}

static void bunk_tick(BunkWorker *b,const RFNoc *noc,int poll,int manual)
{
  if (!bunk_purge(b) || (!poll && !b->more)) return;
  char zone[128]={0};
  if (!rf_noc_display_zone(zone)) zone[0]=0;
  RFCivil date=rf_date_today();
  if (!manual && !b->more && !rf_date_compare(date,b->date) && !strcmp(zone,b->zone) &&
      SDL_GetTicks()-b->last<30000u) return;
  b->date=date;
  snprintf(b->zone,sizeof b->zone,"%s",zone);
  int result=rf_bunk_sync_step(noc,b->store,date,zone);
  b->last=SDL_GetTicks();
  b->more=result==2;
  SDL_LockMutex(b->worker->lock);
  RFSyncStatus *sync=&b->worker->sync;
  sync->bunk_disabled=result==-2;
  record_poll(&sync->bunk,result==RF_UNAUTHORIZED ? RF_UNAUTHORIZED :
    result<0 ? RF_STALE : b->more ? RF_CONNECTING : RF_CURRENT);
  SDL_UnlockMutex(b->worker->lock);
  if (result==-2 || result==RF_UNAUTHORIZED) {
    session_lost(b->worker);
    (void)bunk_purge(b);
    return;
  }
  /* Never clear a sibling's denial racing an in-flight publication. */
  if (result==1) SDL_AtomicCAS(&b->worker->bunk_revoked,BUNK_HIDDEN,BUNK_VISIBLE);
  if (result==1 || result<0) publish_revision(b->worker);
}
// @relation(RF-SW-BUNK-SYNC, scope=range_end)

static void backfill_asset_change(void *context, int op, const char *schema,
                                  const char *table, sqlite3_int64 id)
{
  (void)id;
  if (op == SQLITE_DELETE && !strcmp(schema,"main") && !strcmp(table,"noc_assets"))
    *(int *)context = 1;
}

static int backfill_turn(RFNocWorker *w, const RFNoc *noc, RFStore *db, RFHistoryChange *change)
{
  /* A page can revoke an off-screen photo, and a denied page can purge it
   * without reporting a history change. Watch asset deletions (including
   * photos not yet decoded) on this worker-owned connection. Notify only
   * after the page returns; rollback may cause harmless revalidation. */
  int retired = 0;
  sqlite3_update_hook(db->db, backfill_asset_change, &retired);
  int backlog = rf_noc_backfill(noc,db,(int64_t)time(NULL),change);
  sqlite3_update_hook(db->db, NULL, NULL);
  /* Recheck selection after I/O. Only a committed page starts the public
   * backfill indicator, and an empty work queue clears it. */
  SDL_LockMutex(w->lock);
  int backfilling=backlog && (*change->id || w->sync.backfilling);
  int activity_changed=w->sync.backfilling!=backfilling;
  w->sync.backfilling=backfilling;
  int relevant = *change->id && change->module == w->module && *w->selected;
  char current[RF_ID_SIZE];
  snprintf(current,sizeof current,"%s",w->selected);
  SDL_UnlockMutex(w->lock);
  if (relevant && (!strcmp(change->id,current) || (change->module == RF_FLOOR &&
      rf_group_contains(db,current,change->id)))) publish_revision(w);
  else {
    if (retired) SDL_AtomicIncRef(&w->photo_revision);
    if (activity_changed || retired) wake_ui(w);
  }
  return backlog;
}

/* Only catalogs with the new receipt contract can certify that a marker
 * change left the selected room's history unchanged. Older peers still poll. */
static sqlite3_int64 room_stamp(RFStore *db,const char *id)
{
  sqlite3_stmt *s=NULL;
  sqlite3_int64 stamp=0;
  if (sqlite3_prepare_v2(db->db,"SELECT j.stamp FROM noc_history_jobs j JOIN chat_heads h "
      "ON h.module=j.module AND h.thread=j.id WHERE j.module=1 AND j.id=?1 AND h.revision>0",
      -1,&s,NULL)==SQLITE_OK && sqlite3_bind_text(s,1,id,-1,SQLITE_STATIC)==SQLITE_OK &&
      sqlite3_step(s)==SQLITE_ROW) stamp=sqlite3_column_int64(s,0);
  sqlite3_finalize(s);
  return stamp;
}

static int work(void *opaque)
{
  RFNocWorker *w = opaque;
  RFStore db={0};
  int rc=SQLITE_BUSY;
  while (!SDL_AtomicGet(&w->stop)) {
    rc=rf_store_open_nowait(&db,w->profile.db);
    if ((rc&255)!=SQLITE_BUSY && (rc&255)!=SQLITE_LOCKED) break;
    /* Let the other writer finish; don't sit inside SQLite's busy handler
     * while the UI may be trying to join this thread. */
    (void)SDL_SemWaitTimeout(w->startup_wake,100);
  }
  if (SDL_AtomicGet(&w->stop)) {
    rf_store_close(&db);
    return 0;
  }
  if (rc!=SQLITE_OK) {
    SDL_LockMutex(w->lock);
    w->sync.stopped=1;
    w->sync.floor.state=w->sync.mess.state=RF_STALE;
    SDL_UnlockMutex(w->lock);
    publish_revision(w);
    return 1;
  }
  BunkWorker bunk={.worker=w,.store=&db};
  int eligible=rf_noc_bunk_eligible(w);
  if (eligible && !rf_noc_watch_auth(&w->profile.session_watch)) {
    session_lost(w);
    (void)bunk_purge(&bunk);
    rf_store_close(&db);
    return 1;
  }
  RFNoc noc = { w->profile.origin, w->profile.pat, w->profile.ca, rf_noc_reads_create() };
  Uint32 last_poll = SDL_GetTicks() - 2000u;
  RFModule previous_module = 0;
  sqlite3_int64 loaded_stamp=0;
  char previous[RF_ID_SIZE] = "", expanding[RF_ID_SIZE]="";
  int backlog = 0, assets = 0;
  unsigned turns = 0;
  Uint32 mail_poll=SDL_GetTicks()-60000u, roots_poll=SDL_GetTicks()-60000u;
  int mail_work=0, mail_phase=0, rec_more=0, rec_bodies=0;
  while (!SDL_AtomicGet(&w->stop)) {
    /* Artwork and page continuations must not each trigger a full list poll. */
    int manual=SDL_AtomicSet(&w->refresh,0);
    int poll = manual || SDL_GetTicks() - last_poll >= 2000u;
    /* Age protected photos even when offline or no downloads are pending. */
    if (poll) (void)rf_assets_age_photos(&db, time(NULL), RF_ORIGINAL_BYTES);
    int before = sqlite3_total_changes(db.db);
    if (poll) {
      /* Reconcile removals before dispatching pending prompts/replies, including
       * on the first poll after returning from offline use. */
      int floor = rf_noc_poll(&noc, &db, RF_FLOOR, "");
      if (SDL_AtomicGet(&w->stop)) break;
      int mess = rf_noc_poll(&noc, &db, RF_MESS, "");
      if (SDL_AtomicGet(&w->stop)) break;
      if (!manual) (void)rf_noc_dispatch_current(&noc,&db,publish_revision,w,floor==RF_CURRENT,mess==RF_CURRENT);
      count_queues(w,&db);
      if (SDL_AtomicGet(&w->stop)) break;
      if (manual || SDL_GetTicks()-roots_poll>=60000u) {
        if (rf_noc_roots(&noc,&db)) roots_poll=SDL_GetTicks();
        else roots_poll=SDL_GetTicks()-50000u; /* Retry after ten seconds. */
      }
      if (SDL_AtomicGet(&w->stop)) break;
      backlog = floor > 0 || mess > 0;
      assets = mess > 0;
      SDL_LockMutex(w->lock);
      int changed=record_poll(&w->sync.floor,floor);
      changed |= record_poll(&w->sync.mess,mess);
      SDL_UnlockMutex(w->lock);
      if (changed ||
          before != sqlite3_total_changes(db.db)) publish_revision(w);
    }
    SDL_LockMutex(w->lock);
    RFModule module = w->module;
    char selected[RF_ID_SIZE];
    memcpy(selected, w->selected, sizeof selected);
    SDL_UnlockMutex(w->lock);
    before = sqlite3_total_changes(db.db);
    /* Fetch one selected Chat page per turn, ahead of unrelated children.
     * Stop on selection changes, completion or errors; keep normal retries. */
    if (*expanding && (module!=RF_FLOOR || strcmp(expanding,selected) ||
        !rf_noc_chat_older(&db,selected))) expanding[0]=0;
    if (!SDL_AtomicGet(&w->stop) && (module==RF_FLOOR || module==RF_MESS) && *selected &&
        (*expanding || poll || module != previous_module || strcmp(selected, previous))) {
      int job=module==RF_FLOOR && !strncmp(selected,"request-",8);
      sqlite3_int64 stamp=module==RF_MESS ? room_stamp(&db,selected) : 0;
      int unchanged=!manual && stamp>0 && stamp==loaded_stamp && module==previous_module && !strcmp(selected,previous);
      int result = job || unchanged ? RF_CURRENT : rf_noc_poll(&noc,&db,module,selected);
      if (*expanding && result!=RF_CURRENT) expanding[0]=0;
      loaded_stamp=result==RF_CURRENT ? stamp : 0;
      if (module==RF_FLOOR && !SDL_AtomicGet(&w->stop)) {
        if (!job && result==RF_CURRENT) (void)rf_noc_schedule_group(&db,selected);
        int live=rf_floor_live(&noc,&db,selected);
        if (job && !live) result=RF_STALE;
      }
      SDL_LockMutex(w->lock);
      int changed = module == w->module && !strcmp(selected, w->selected) &&
        record_poll(&w->sync.history,result);
      SDL_UnlockMutex(w->lock);
      if (changed) publish_revision(w);
    }
    /* A manual read must neither dispatch nor reset the ordinary send timer. */
    if (manual) rf_noc_mail_refresh(w);
    else if (poll) last_poll = SDL_GetTicks();
    int rec_changed=module==RF_REC && *selected && (previous_module!=RF_REC || strcmp(previous,selected));
    previous_module = module;
    memcpy(previous, selected, sizeof previous);
    if (before != sqlite3_total_changes(db.db)) publish_revision(w);
    SDL_LockMutex(w->lock);
    unsigned generation=w->link_generation;
    int work=w->link_pending;
    RFRoute link;
    if (work) link=w->link;
    SDL_UnlockMutex(w->lock);
    if (work) {
      int rc=rf_noc_resolve(&noc,&db,&link,work==2);
      SDL_LockMutex(w->lock);
      if (generation==w->link_generation) {
        w->link_pending=rc<0 ? 2 : 0;
        w->link_result=rc<0 ? 0 : rc ? 1 : -1;
      }
      SDL_UnlockMutex(w->lock);
      publish_revision(w);
    }
    char kind[16], path[RF_ID_SIZE], body[2048];
    SDL_LockMutex(w->lock);
    int pending = w->a_pending;
    if (pending) {
      memcpy(kind, w->a_kind, sizeof kind);
      memcpy(path, w->a_path, sizeof path);
      memcpy(body, w->a_body, sizeof body);
      w->a_pending = 0;
      w->a_running = 1;
    }
    SDL_UnlockMutex(w->lock);
    if (pending) {
      char result[96];
      int projection_changed = 0;
      static const char *const names[] = {
        "ACTION FAILED", "ACTION ACCEPTED", "ACTION OUTCOME UNKNOWN",
        "ACTION REJECTED"
      };
      RFNocReport *report = &w->staging;
      memset(report, 0, sizeof *report);
      if (!strcmp(kind,"mail-action")) {
        report->mail_job=w->mail_job;
        rf_noc_mail_action(&noc,&db,w->mail_job);
        RFMailJob *job=w->mail_job;
        if (job->op==MAIL_ATTACHMENT && !job->error) {
          unsigned char *bytes=job->data;
          job->error=rf_attachment_decode(bytes,job->length,&job->data,&job->width,&job->height,&job->external);
          if (job->external) job->data=bytes;
          else if (job->width) job->original=bytes;
          else free(bytes);
        }
        if (w->mail_job->ok && w->mail_job->op<=MAIL_ARCHIVE) SDL_AtomicIncRef(&w->mail_revision);
        snprintf(result,sizeof result,"MAIL ACTION");
      } else if (!strcmp(kind, "mail")) {
        /* The slot remains exclusively owned until outcome consumption. */
        int ok = rf_noc_mail(&noc, &db, &w->mail);
        snprintf(result, sizeof result, "%s", ok==2 ? "MAIL CACHED" : ok ? "MAIL READY" : "MAIL FAILED");
      } else if (!strcmp(kind,"responses")) {
        int ok=rf_floor_responses(&noc,&db,path,atoi(body));
        snprintf(report->session,sizeof report->session,"%s",path);
        report->count=ok;
        snprintf(result,sizeof result,"FLOOR RESPONSES");
      } else if (!strcmp(kind,"present")) {
        int tier,errors;
        int ok=sscanf(body,"%d:%d",&tier,&errors)==2 && rf_floor_present(&noc,&db,path,tier,errors);
        snprintf(report->session,sizeof report->session,"%s",path);
        snprintf(result,sizeof result,"%s",ok ? "TIER UPDATED" : "TIER FAILED");
        projection_changed=ok;
      } else if (!strcmp(kind,"floor-view")) {
        int tip,hide,usage;
        int ok=sscanf(body,"%d:%d:%d",&tip,&hide,&usage)==3 && rf_floor_view(&noc,&db,path,tip,hide,usage);
        snprintf(report->session,sizeof report->session,"%s",path);
        if (ok) (void)rf_noc_schedule_group(&db,path);
        snprintf(result,sizeof result,"%s",ok ? "TIER UPDATED" : "TIER FAILED");
        projection_changed=ok;
      } else if (!strcmp(kind,"tier") || !strcmp(kind,"expand")) {
        snprintf(report->session, sizeof report->session, "%s", path);
        int ok = rf_noc_change_tier(&noc, &db, path, body[0] - '0');
        if (ok && !strcmp(kind,"expand")) snprintf(expanding,sizeof expanding,"%s",path);
        if (ok) (void)rf_noc_schedule_group(&db,path);
        snprintf(result, sizeof result, "%s", ok ? "TIER UPDATED" : "TIER FAILED");
        if (ok) publish_revision(w);
      } else if (!strcmp(kind, "statistics")) {
        snprintf(report->session, sizeof report->session, "%s", path);
        if (rf_noc_statistics(&noc, &db, path))
          report->count = (size_t)rf_noc_dashboard(&db, path, &report->stats);
        snprintf(result, sizeof result, "%s", report->count ? "STATISTICS UPDATED" : "STATISTICS FAILED");
      } else if (!strcmp(kind, "mess-read")) {
        snprintf(report->session,sizeof report->session,"%s",path);
        projection_changed = rf_noc_can_queue(&db,RF_MESS,path) &&
          rf_noc_mess_read(&noc,&db,path,body);
        snprintf(result,sizeof result,"%s",projection_changed ? "READ CONFIRMED" : "READ UNCONFIRMED");
      } else if (!strcmp(kind, "packs")) {
        /* path carries the room; stage the catalog off-thread. */
        int ok = rf_noc_packs(&noc, &db, path);
        projection_changed = ok;
        (void)snprintf(result, sizeof result, "%s",
                       ok ? "PACKS UPDATED" : "PACKS FAILED");
      } else if (!strcmp(kind, "pack-assets")) {
        /* path carries the room, body the pack id; stage its assets. */
        int ok = rf_noc_pack_assets(&noc, &db, path, body);
        projection_changed = ok;
        (void)snprintf(result, sizeof result, "%s",
                       ok ? "PACK ASSETS UPDATED" : "PACK ASSETS FAILED");
      } else if (!strcmp(kind, "import-pack")) {
        /* path carries the room, body the pack id; gated private import. */
        int outcome = rf_noc_import_pack(&noc, &db, path, body);
        projection_changed = outcome == RF_ACTION_ACCEPTED;
        (void)snprintf(result, sizeof result, "%s",
                       (unsigned)outcome < sizeof names / sizeof names[0]
                         ? names[outcome] : "ACTION FAILED");
      } else {
        int outcome = rf_noc_action(&noc, kind, path, body[0] ? body : NULL);
        if (!strcmp(kind,"read")) w->receipt_failed |= outcome!=RF_ACTION_ACCEPTED;
        else if (outcome==RF_ACTION_ACCEPTED) SDL_AtomicSet(&w->refresh,1);
        (void)snprintf(result, sizeof result, "%s",
                       (unsigned)outcome < sizeof names / sizeof names[0]
                         ? names[outcome] : "ACTION FAILED");
      }
      SDL_LockMutex(w->lock);
      /* Ordinary polling continues during a burst. Force a full refresh once
       * at the end, even if a stale receipt somewhere in the batch failed. */
      if (!strcmp(kind,"read")) {
        if (!w->receipt_count) SDL_AtomicSet(&w->refresh,1);
        strcpy(result,w->receipt_count ? "Updating read state…" :
          w->receipt_failed ? "Some read changes not confirmed — check after refresh" : "Read state updated");
        if (!w->receipt_count) w->receipt_failed=0;
      }
      (void)snprintf(w->outcome, sizeof w->outcome, "%s", result);
      rf_statistics_clear(&w->report.stats);
      w->report = *report;
      report->stats=(RFStatistics){0};
      w->a_running = 0;
      SDL_UnlockMutex(w->lock);
      if (projection_changed) publish_revision(w);
      else wake_ui(w);
    }
    /* Only misses and non-photo artwork need the network worker. */
    RFImageJob job;
    SDL_LockMutex(w->lock);
    int fetch=image_claim(w,0,&job);
    SDL_UnlockMutex(w->lock);
    if (fetch) {
      RFAsset key={.part=(job.part==RF_PHOTO_FULL || job.part==RF_POD_PREVIEW) ? -1 : job.part};
      strcpy(key.room,job.thread); strcpy(key.event,job.event);
      key.kind=rf_asset_kind(&db,&key);
      int podcast=!strncmp(key.event,"podart:",7);
      int photo=key.part==-1 && !podcast && strncmp(key.event,"rec:",4) && !rf_pack_media_event_is(key.event);
      RFImageResult result={0};
      if (photo) result.photo_source=rf_asset_photo_acquire(&db,&key);
      if (sync_image(&noc,&db,&key,result.photo_source,time(NULL)) && image_grant(&db,&key)) {
        if (photo) (void)cached_photo(&db,&job,&result);
        else (void)cached_artwork(&db,&job,&result);
      }
      image_finish(w,&job,result.rgba || key.part==-1 ? &result : NULL);
    }
    /* Keep mail and history moving independently of the artwork backlog. */
    ++turns;
    if (eligible && !SDL_AtomicGet(&w->stop)) bunk_tick(&bunk,&noc,poll,manual);
    int rec_catalog=poll || rec_more;
    if ((rec_catalog || rec_changed || rec_bodies) && !SDL_AtomicGet(&w->stop)) {
      int result=rf_rec_step(&noc,&db,rec_catalog,module==RF_REC ? selected : "");
      rec_more=result==2;
      rec_bodies=result>0 || (rec_catalog && result==0);
      if (result>=0) assets=1; /* REC does not depend on a successful MESS poll. */
      SDL_LockMutex(w->lock);
      int changed=0;
      /* A timeout or a cached body is not evidence that rejected
       * credentials work again. Only an accepted sync can clear that state. */
      if ((rec_catalog || result<0) &&
          (w->sync.rec.state!=RF_UNAUTHORIZED || (rec_catalog && result>=0))) {
        int absent=result==-2;
        changed=w->sync.rec_absent!=absent;
        w->sync.rec_absent=absent;
        changed|=record_poll(&w->sync.rec,result==RF_UNAUTHORIZED ? RF_UNAUTHORIZED :
          absent || rec_more ? RF_CONNECTING : result<0 ? RF_STALE : RF_CURRENT);
      }
      /* Body hydration changes readers but never the subscription totals
       * or article ordering. Catalog pages may include visible deltas. */
      int hydrating=rec_catalog ? result>=0 && w->sync.rec_hydrating : result>0;
      changed|=w->sync.rec_hydrating!=hydrating;
      w->sync.rec_hydrating=hydrating;
      if (rec_catalog && result>0) ++w->sync.rec_revision;
      if (!rec_catalog && result>0) ++w->sync.rec_body_revision;
      SDL_UnlockMutex(w->lock);
      if (changed || result>0) wake_ui(w);
    }
    if (assets && !pending && !fetch)
      assets = enrich_burst(w, &noc, &db, module, selected);
    else if (assets && !pending && fetch && turns%16==0 && !SDL_AtomicGet(&w->stop))
      (void)enrich(w,&noc,&db,time(NULL)); /* Continuous visible demand must not starve the durable queue. */
    int catalog=SDL_GetTicks()-mail_poll>=60000u || SDL_AtomicGet(&w->mail_refresh);
    if ((catalog || mail_work) && !pending && !fetch && (!backlog || turns%3!=0) && !SDL_AtomicGet(&w->stop)) {
      if (catalog) SDL_AtomicSet(&w->mail_refresh,0);
      int result=rf_mail_step(&noc,&db,catalog);
      if (catalog) mail_poll=SDL_GetTicks();
      mail_work=result>0 || (catalog && result==0);
      /* Only the worker needs the previous phase to invalidate mail views. */
      int phase=result<0 ? -1 : mail_work ? 0 : 1;
      int mail_changed=result==2 || phase!=mail_phase;
      mail_phase=phase;
      SDL_LockMutex(w->lock);
      /* An unchanged catalog still schedules a local check for missing pages.
       * Only a real manifest, page or body batch starts visible activity. */
      int hydrating=result>0 || (catalog && result==0 && w->sync.hydrating);
      int changed=w->sync.hydrating!=hydrating;
      w->sync.hydrating=hydrating;
      if (catalog || result<0) changed |= record_poll(&w->sync.mail,result<0 ? RF_STALE : RF_CURRENT);
      if (catalog && w->sync.refreshing && !SDL_AtomicGet(&w->refresh)) {
        w->sync.refreshing=0;
        changed=1;
      }
      SDL_UnlockMutex(w->lock);
      if (mail_changed) SDL_AtomicIncRef(&w->mail_revision);
      if (changed || mail_changed) wake_ui(w);
    } else if (backlog && (!fetch || turns % 4 == 0) && !SDL_AtomicGet(&w->stop)) {
      RFHistoryChange change;
      backlog = backfill_turn(w, &noc, &db, &change);
      /* Skip only the idle delay. Recheck stop, foreground requests, poll
       * deadlines and the durable fair queue before fetching another page. */
      if (change.more) continue;
    }
    if (*expanding) continue;
    for (int i = 0; i < 20 && !SDL_AtomicGet(&w->stop); ++i) {
      SDL_Delay(100);
      SDL_LockMutex(w->lock);
      /* Wake early when the UI queues an action (packs, import) or an artwork
       * fetch so the picker and previews stay responsive instead of waiting
       * out the full inter-sync pause. */
      int changed = module != w->module || strcmp(selected, w->selected) ||
                    w->link_pending || w->a_pending || image_sync_pending(w);
      SDL_UnlockMutex(w->lock);
      if (changed || bunk.more || SDL_AtomicGet(&w->bunk_revoked)==BUNK_PURGE ||
          backlog || assets || mail_work || rec_more || rec_bodies || SDL_AtomicGet(&w->refresh) || SDL_AtomicGet(&w->mail_refresh) || SDL_GetTicks() - last_poll >= 2000u) break;
    }
  }
  (void)bunk_purge(&bunk);
  rf_noc_reads_destroy(noc.reads);
  rf_noc_watch_auth(NULL);
  rf_store_close(&db);
  return 0;
}

int rf_noc_worker_start(RFNocWorker *w)
{
  w->wake_event = SDL_RegisterEvents(1);
  if (w->wake_event == (Uint32)-1 || !rf_noc_platform_init())
    return 0;
  w->thread = SDL_CreateThread(work, "NOC sync", w);
  if (!w->thread) rf_noc_platform_shutdown();
  /* Thread/condition exhaustion degrades to the original sync path. */
  else if ((w->photo_wake=SDL_CreateCond()))
    w->photo_thread=SDL_CreateThread(photo_work,"HELM photos",w);
  return w->thread != NULL;
}

static int enqueue(RFNocWorker *w, const char *kind, const char *path,
                   const char *json, const RFMailQuery *mail, RFMailJob *job)
{
  if (!w || !kind || !path || strlen(kind) >= sizeof w->a_kind ||
      strlen(path) >= sizeof w->a_path) return 0;
  int ok = 0;
  SDL_LockMutex(w->lock);
  if (!w->a_pending && !w->a_running && !w->outcome[0]) {
    if (mail) w->mail = *mail;
    w->mail_job=job;
    (void)snprintf(w->a_kind, sizeof w->a_kind, "%s", kind);
    (void)snprintf(w->a_path, sizeof w->a_path, "%s", path);
    (void)snprintf(w->a_body, sizeof w->a_body, "%s", json ? json : "");
    w->a_pending = 1;
    ok = 1;
  } else if (!strcmp(kind,"read") && !json && strlen(path)<sizeof w->receipts[0]) {
    size_t capacity=SDL_arraysize(w->receipts);
    size_t tail=(w->receipt_head+w->receipt_count)%capacity;
    /* Coalesce adjacent duplicate taps, not requests across a bulk read. */
    const char *last=w->receipt_count ? w->receipts[(tail+capacity-1)%capacity] :
      !strcmp(w->a_kind,"read") && !w->outcome[0] && strcmp(path,"/api/pi-sessions/read") ? w->a_path : NULL;
    if (last && !strcmp(last,path)) ok=1;
    else if (w->receipt_count<capacity) {
      strcpy(w->receipts[tail],path);
      ++w->receipt_count;
      ok=1;
    }
  }
  SDL_UnlockMutex(w->lock);
  return ok;
}

int rf_noc_worker_action(RFNocWorker *w, const char *kind, const char *path, const char *json)
{
  return kind && strcmp(kind, "mail") && strcmp(kind,"mail-action") && enqueue(w, kind, path, json, NULL, NULL);
}

unsigned rf_noc_mail_revision(RFNocWorker *w)
{
  return w ? (unsigned)SDL_AtomicGet(&w->mail_revision) : 0;
}

void rf_noc_mail_refresh(RFNocWorker *w)
{
  if (w) SDL_AtomicSet(&w->mail_refresh,1);
}

int rf_noc_worker_mail(RFNocWorker *w, const RFMailQuery *query)
{
  return query && enqueue(w, "mail", "", NULL, query, NULL);
}

int rf_noc_worker_mail_action(RFNocWorker *w,RFMailJob *job)
{
  return job && enqueue(w,"mail-action","",NULL,NULL,job);
}

int rf_noc_worker_busy(const RFNocWorker *w)
{
  if (!w) return 0;
  int busy;
  SDL_LockMutex(w->lock);
  busy = w->a_pending || w->a_running || w->outcome[0];
  SDL_UnlockMutex(w->lock);
  return busy;
}

int rf_noc_worker_outcome(RFNocWorker *w, char *out, size_t size, RFNocReport *report)
{
  if (!w) return 0;
  int has = 0;
  SDL_LockMutex(w->lock);
  if (w->outcome[0]) {
    (void)snprintf(out, size, "%s", w->outcome);
    *report = w->report;
    w->report.stats=(RFStatistics){0};
    w->mail_job=NULL;
    w->outcome[0] = '\0';
    /* Promote under the same lock so nothing can overtake a receipt or
     * overwrite an unconsumed report (including mail and statistics). */
    if (w->receipt_count) {
      strcpy(w->a_kind,"read");
      strcpy(w->a_path,w->receipts[w->receipt_head]);
      w->a_body[0]=0;
      w->receipt_head=(w->receipt_head+1)%SDL_arraysize(w->receipts);
      --w->receipt_count;
      w->a_pending=1;
    }
    has = 1;
  }
  SDL_UnlockMutex(w->lock);
  return has;
}

void rf_noc_worker_select(RFNocWorker *w, RFModule module, const char *thread)
{
  if (!w) return;
  SDL_LockMutex(w->lock);
  if (module != w->module || strcmp(thread, w->selected))
    w->sync.history=(RFSyncRow){0};
  w->sync.selected=(module==RF_FLOOR || module==RF_MESS) && !!*thread;
  w->module = module;
  snprintf(w->selected, sizeof w->selected, "%s", thread);
  SDL_UnlockMutex(w->lock);
}

void rf_noc_worker_link(RFNocWorker *w,const RFRoute *route)
{
  SDL_LockMutex(w->lock);
  ++w->link_generation;
  if (route) w->link=*route;
  w->link_pending=route!=NULL;
  w->link_result=0;
  SDL_UnlockMutex(w->lock);
}

int rf_noc_link_result(RFNocWorker *w)
{
  SDL_LockMutex(w->lock);
  int result=w->link_result;
  SDL_UnlockMutex(w->lock);
  return result;
}

unsigned rf_noc_worker_revision(RFNocWorker *w)
{
  return w ? (unsigned)SDL_AtomicGet(&w->revision) : 0;
}

unsigned rf_noc_worker_photo_revision(RFNocWorker *w)
{
  return w ? (unsigned)SDL_AtomicGet(&w->photo_revision) : 0;
}

unsigned rf_noc_worker_pack_revision(RFNocWorker *w)
{
  return w ? (unsigned)SDL_AtomicGet(&w->pack_revision) : 0;
}

static int image_request(RFNocWorker *w,const char *thread,const char *event,int part,int speculative)
{
  if (!w || !thread || !*thread || !event || !*event ||
      strlen(thread) >= RF_ID_SIZE || strlen(event) >= 512) return 0;
  if (part==RF_POD_PREVIEW && (strncmp(event,"podart:",7) || !rf_rec_id(thread) || !rf_rec_id(event+7))) return 0;
  if (speculative && !w->photo_thread) return 0;
  int rc = 0;
  SDL_LockMutex(w->lock);
  for (int i = 0; i < w->m_req_n && !rc; ++i)
    if (!strcmp(w->m_req[i].thread, thread) && !strcmp(w->m_req[i].event, event) &&
        w->m_req[i].part == part) {
      if (!speculative) w->m_req[i].speculative=0;
      rc=1;
    }
  for (int i = 0; i < w->m_ready_n && !rc; ++i)
    if (!strcmp(w->m_ready[i].thread, thread) && !strcmp(w->m_ready[i].event, event) &&
        w->m_ready[i].part == part) rc = 1;
  int capacity = (int)SDL_arraysize(w->m_req);
  int local=w->photo_thread && (part==RF_POD_PREVIEW || ((part==-1 || part==RF_PHOTO_FULL) &&
    !rf_pack_media_event_is(event)));
  if (!rc && !speculative && w->m_req_n==capacity) {
    for (int i=capacity-1;i>=0;--i) if (w->m_req[i].speculative && w->m_req[i].state==IMAGE_LOCAL) {
      image_remove(w,i);
      break;
    }
  }
  /* Never displace active work. A local lookup can supersede speculative
   * network artwork; only a viewer tap can displace another local job. */
  if (!rc && !speculative && w->m_req_n==capacity && (local || part==RF_PHOTO_FULL)) {
    for (int tail=capacity-1;tail>=0;--tail) {
      RFImageJob *old=&w->m_req[tail];
      if (old->state!=IMAGE_LOCAL && old->state!=IMAGE_SYNC) continue;
      if (part!=RF_PHOTO_FULL && (old->state!=IMAGE_SYNC || old->part==RF_PHOTO_FULL)) continue;
      image_remove(w,tail);
      break;
    }
  }
  if (!rc && w->m_req_n < capacity) {
    /* A tap takes precedence over speculative previews. The next window
     * pass can request the displaced tail again if it is still visible. */
    int i = w->m_req_n;
    if (part == RF_PHOTO_FULL) {
      i = 0;
      memmove(w->m_req+1,w->m_req,(size_t)w->m_req_n*sizeof w->m_req[0]);
    }
    snprintf(w->m_req[i].thread, sizeof w->m_req[i].thread, "%s", thread);
    snprintf(w->m_req[i].event, sizeof w->m_req[i].event, "%s", event);
    w->m_req[i].speculative=speculative;
    w->m_req[i].part = part;
    w->m_req[i].state=local ? IMAGE_LOCAL : IMAGE_SYNC;
    w->m_req[i].queued=SDL_GetTicks();
    ++w->m_req_n;
    if (local) SDL_CondSignal(w->photo_wake);
    rc = 1;
  }
  SDL_UnlockMutex(w->lock);
  return rc;
}

int rf_noc_worker_media_request(RFNocWorker *w,const char *thread,const char *event,int part)
{ return image_request(w,thread,event,part,0); }

int rf_noc_worker_podcast_ahead(RFNocWorker *w,const char *thread,const char *event)
{ return image_request(w,thread,event,RF_POD_PREVIEW,1); }

void rf_noc_worker_podcast_reset(RFNocWorker *w)
{
  if (!w) return;
  SDL_LockMutex(w->lock);
  for (int i=w->m_req_n-1;i>=0;--i)
    if (w->m_req[i].speculative && w->m_req[i].state==IMAGE_LOCAL) image_remove(w,i);
  SDL_UnlockMutex(w->lock);
}

int rf_noc_worker_pack_media_request(RFNocWorker *w, const char *room,
                                     const char *pack, const char *asset)
{
  char event[RF_PACK_MEDIA_EVENT_SIZE];
  if (!w || !room || !*room ||
      rf_pack_media_event_of(event, sizeof event, pack, asset) != 0)
    return 0;
  return rf_noc_worker_media_request(w, room, event, 0);
}

int rf_noc_worker_media_take(RFNocWorker *w, char *thread, char *event,
                             int *part, unsigned char **rgba, int *width,
                             int *height, int64_t *photo_source, RFPhotoTiming *timing)
{
  if (!w) return 0;
  SDL_LockMutex(w->lock);
  int rc = w->m_ready_n > 0;
  if (rc) {
    if (thread) snprintf(thread, RF_ID_SIZE, "%s", w->m_ready[0].thread);
    if (event) snprintf(event, 512, "%s", w->m_ready[0].event);
    if (part) *part = w->m_ready[0].part;
    if (rgba) *rgba = w->m_ready[0].rgba;
    if (width) *width = w->m_ready[0].w;
    if (height) *height = w->m_ready[0].h;
    if (photo_source) *photo_source = w->m_ready[0].photo_source;
    if (timing) *timing=w->m_ready[0].timing;
    for (int i = 1; i < w->m_ready_n; ++i) w->m_ready[i - 1] = w->m_ready[i];
    w->m_ready_n--;
    if (w->photo_thread) SDL_CondSignal(w->photo_wake);
  }
  SDL_UnlockMutex(w->lock);
  return rc;
}

void rf_noc_worker_close(RFNocWorker *w)
{
  if (!w) return;
  if (w->thread) {
    SDL_LockMutex(w->lock);
    SDL_AtomicSet(&w->stop, 1);
    if (w->photo_thread) SDL_CondSignal(w->photo_wake);
    SDL_UnlockMutex(w->lock);
    SDL_SemPost(w->startup_wake);
    if (w->photo_thread) SDL_WaitThread(w->photo_thread,NULL);
    SDL_WaitThread(w->thread, NULL);
    rf_noc_platform_shutdown();
  }
  for (int i = 0; i < w->m_ready_n; ++i) free(w->m_ready[i].rgba);
  if (w->photo_wake) SDL_DestroyCond(w->photo_wake);
  SDL_DestroySemaphore(w->startup_wake);
  SDL_DestroyMutex(w->lock);
  rf_noc_profile_clear(&w->profile);
  rf_statistics_clear(&w->report.stats);
  if (w->mail_job) {
    free(w->mail_job->original);
    free(w->mail_job->data);
  }
  free(w->mail_job);
  free(w);
}
