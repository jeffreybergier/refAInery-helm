#include "media_lane.h"
#include "noc_media.h"

#include <SDL.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#define BIT(a) RF_MEDIA_BIT(a)
#define MAIL_CAP 32u
#define PLAY_CAP 64u
#define AUTH_PREF "media-auth-v1"

typedef struct { RFMediaRequest request; uint64_t ticket; RFMediaResult local_failure; } Mail;
typedef struct { uint64_t play, sequence; RFMediaKey item; char wire[37], basis[RF_MEDIA_ID_CAP]; } Play;

#ifdef RF_HELM_MEDIA
static void uuid(char out[37]);
static int due(uint32_t now,uint32_t at);
#include "podcast_cache.inc"
#endif

struct RFMediaWorker {
  SDL_Thread *thread;
  SDL_mutex *mutex;
  SDL_cond *wake;
  SDL_atomic_t stopping, foreground, done, pending_interrupts;
  RFNocProfile profile;
  char ns[RF_MEDIA_ID_CAP];
  RFMediaWorkerStatus status;
  Mail mail[MAIL_CAP];
  RFMediaOutcome outcomes[MAIL_CAP];
  unsigned head, count, out_head, out_count, reserved;
  uint64_t ticket;
  RFRoute route;
  uint64_t generation;
  RFMediaResult link_result;
  int reconcile, art_state;
  RFMediaKey art;
  unsigned char *rgba;
  int width, height;
  RFMediaResult art_result;
};

typedef struct {
  RFMediaWorker *owner;
  RFMediaLane lane;
  Play plays[PLAY_CAP];
  size_t play_next;
  RFMediaConnection connection;
  RFMediaResult diagnostic;
  RFMediaUsage usage;
  uint32_t catalog_at, work_at, reconcile_at, index_at;
  uint64_t catalog_revision;
  char last_device[RF_MEDIA_ID_CAP];
  int need_catalog, indexes_done;
#ifdef RF_HELM_MEDIA
  PodCache podcasts;
  unsigned podcast_turn;
#endif
} Engine;

static int active(RFMediaWorker *w)
{
  return !SDL_AtomicGet(&w->stopping) && SDL_AtomicGet(&w->foreground);
}

static int cancelled(void *context) { return !active(context); }

static int transfer_cancelled(void *context)
{
  RFMediaWorker *w=context;
  return cancelled(w) || SDL_AtomicGet(&w->pending_interrupts);
}

static int interrupts_transfer(RFMediaAction action)
{
  return action==RF_MEDIA_DEVICE_PAUSE || action==RF_MEDIA_DEVICE_CANCEL;
}

static int same_key(const RFMediaKey *a,const RFMediaKey *b)
{
  return !strcmp(a->scope,b->scope) && !strcmp(a->id,b->id);
}

static void status(Engine *e,RFMediaResult error)
{
  RFMediaWorker *w=e->owner;
  SDL_LockMutex(w->mutex);
  w->status.connection=e->connection;
  w->status.catalog_revision=e->catalog_revision;
  w->status.catalog_ready=1;
  w->status.access=e->lane.access;
  w->status.usage=e->usage;
  w->status.error=error;
  ++w->status.revision;
  SDL_UnlockMutex(w->mutex);
}

static void usage(Engine *e)
{
  RFMediaUsage current={0};
  if (rf_media_disk_usage(e->lane.disk,&current)==RF_MEDIA_OK) e->usage=current;
}

static void uuid(char out[37])
{
  unsigned char b[16];
  sqlite3_randomness(sizeof b,b);
  b[6]=(b[6]&15)|64; b[8]=(b[8]&63)|128;
  static const char hex[]="0123456789abcdef";
  for (int i=0,n=0;i<16;++i) {
    if (i==4 || i==6 || i==8 || i==10) out[n++]='-';
    out[n++]=hex[b[i]>>4]; out[n++]=hex[b[i]&15];
  }
  out[36]=0;
}

static void append_record(RFMediaLane *lane,RFMediaRecord *node)
{
  *lane->end=node;
  lane->end=&node->next;
}

// @relation(RF-SW-MEDIA-HELM-010, RF-SW-MEDIA-HELM-013, RF-SW-MEDIA-HELM-029, scope=range_start, role=Implementation)
static int pending_slot(const RFMediaIntent *i)
{
  if (i->request.action!=RF_MEDIA_DEVICE_DOWNLOAD) return 1;
  return i->transfer!=RF_MEDIA_JOB_COMPLETE &&
    !(i->transfer==RF_MEDIA_JOB_FAILED && !strcmp(i->receipt,"corrupt")) &&
    !(i->transfer==RF_MEDIA_JOB_CANCELLED && !strcmp(i->receipt,"clean"));
}

RFMediaResult rf_media_record_save(RFMediaLane *lane,RFMediaRecord *record,const RFMediaIntent *value)
{
  RFMediaRecord *node=record;
  int pending=pending_slot(value);
  if (!node) {
    if (pending && lane->pending>=RF_MEDIA_RECORD_LIMIT) return RF_MEDIA_BUSY;
    node=calloc(1,sizeof *node);
    if (!node) return RF_MEDIA_NOMEM;
  }
  RFMediaResult r=rf_media_store_intent_put(lane->store,value);
  if (r==RF_MEDIA_OK) {
    if (record) lane->pending-=(size_t)pending_slot(&record->value);
    else append_record(lane,node);
    node->value=*value;
    lane->pending+=(size_t)pending;
  } else if (!record) free(node);
  return r;
}

static RFMediaResult load_record(void *context,const RFMediaIntent *i)
{
  RFMediaLane *lane=context;
  if (strlen(i->order)!=20 || strspn(i->order,"0123456789")!=20 || strlen(i->id)!=36) return RF_MEDIA_CORRUPT;
  uint64_t n=0;
  for (size_t k=0;k<20;++k) {
    unsigned digit=(unsigned)(i->order[k]-'0');
    if (n>(UINT64_MAX-digit)/10) return RF_MEDIA_CORRUPT;
    n=n*10+digit;
  }
  if (n<=lane->order) return RF_MEDIA_CORRUPT;
  RFMediaRecord *node=malloc(sizeof *node);
  if (!node) return RF_MEDIA_NOMEM;
  *node=(RFMediaRecord){.value=*i};
  append_record(lane,node);
  lane->pending+=(size_t)pending_slot(i);
  lane->order=n;
  return RF_MEDIA_OK;
}

static RFMediaResult remove_record(RFMediaLane *lane,RFMediaRecord **p)
{
  RFMediaRecord *i=*p;
  RFMediaResult r=rf_media_store_intent_remove(lane->store,i->value.id);
  if (r==RF_MEDIA_OK) {
    *p=i->next;
    if (!*p) lane->end=p;
    lane->pending-=(size_t)pending_slot(&i->value);
    free(i);
  }
  return r;
}
// @relation(RF-SW-MEDIA-HELM-010, RF-SW-MEDIA-HELM-013, RF-SW-MEDIA-HELM-029, scope=range_end)

static int observation(const RFMediaIntent *i)
{
  return i->request.action==RF_MEDIA_SEND_OBSERVATION;
}

static int same_chain(const RFMediaIntent *a,const RFMediaIntent *b)
{
  return observation(a) && observation(b) && !strcmp(a->wire_play_id,b->wire_play_id);
}

static Play *find_play(Engine *e,const RFMediaObservation *o)
{
  for (size_t n=0;n<PLAY_CAP;++n)
    if (e->plays[n].play==o->play_id && same_key(&e->plays[n].item,&o->item)) return &e->plays[n];
  return NULL;
}

static int live_chain(Engine *e,const char *wire)
{
  for (size_t n=0;n<PLAY_CAP;++n) if (e->plays[n].play && !strcmp(e->plays[n].wire,wire)) return 1;
  return 0;
}

/* Persist the rejected event before sweeping. Even a crash mid-sweep can only
 * discard this chain, never rebase it. Delete rejection markers last. */
static RFMediaResult discard_chain(Engine *e,RFMediaRecord *marker)
{
  RFMediaLane *lane=&e->lane;
  const char *wire=marker->value.wire_play_id;
  for (size_t n=0;n<PLAY_CAP;++n)
    if (e->plays[n].play && !strcmp(e->plays[n].wire,wire)) e->plays[n].play=0;
  for (RFMediaRecord **p=&lane->records;*p;) {
    if (*p==marker || !same_chain(&marker->value,&(*p)->value)) { p=&(*p)->next; continue; }
    RFMediaResult r=remove_record(lane,p);
    if (r!=RF_MEDIA_OK) return r;
  }
  RFMediaRecord **p=&lane->records;
  while (*p!=marker) p=&(*p)->next;
  return remove_record(lane,p);
}

// @relation(RF-SW-MEDIA-HELM-012, RF-SW-MEDIA-HELM-013, scope=range_start, role=Implementation)
static RFMediaResult compact_device(RFMediaLane *lane)
{
  for (RFMediaRecord **p=&lane->records;*p;) {
    RFMediaIntent *i=&(*p)->value;
    if (i->request.action==RF_MEDIA_DEVICE_DOWNLOAD && i->transfer==RF_MEDIA_JOB_CANCELLED &&
        !strcmp(i->receipt,"clean")) {
      RFMediaResult r=rf_media_device_forget_job(lane,i);
      if (r==RF_MEDIA_OK) r=remove_record(lane,p);
      if (r!=RF_MEDIA_OK) return r;
    } else p=&(*p)->next;
  }
  return RF_MEDIA_OK;
}
// @relation(RF-SW-MEDIA-HELM-012, RF-SW-MEDIA-HELM-013, scope=range_end)

// @relation(RF-SW-MEDIA-HELM-029, scope=range_start, role=Implementation)
static RFMediaResult compact(Engine *e,int current)
{
  RFMediaLane *lane=&e->lane;
  for (RFMediaRecord **p=&lane->records;*p;) {
    RFMediaRecord *r=*p;
    RFMediaIntent *i=&r->value;
    if (observation(i) && !strcmp(i->receipt,"drop")) {
      RFMediaResult result=discard_chain(e,r);
      if (result!=RF_MEDIA_OK) return result;
      p=&lane->records; /* sweeping might have deleted a previous node */
      continue;
    }
    if (!strcmp(i->receipt,"ack") && i->request.action!=RF_MEDIA_DEVICE_DOWNLOAD) {
      int keep=observation(i) && live_chain(e,i->wire_play_id);
      for (RFMediaRecord *next=r->next;observation(i) && next;next=next->next) {
        if (!same_chain(i,&next->value)) continue;
        if (!strcmp(next->value.receipt,"ack")) { keep=0; break; }
        keep=1;
      }
      if (!keep && observation(i))
        for (RFMediaRecord *next=r->next;next;next=next->next)
          if (!next->value.frozen && !strcmp(next->value.predecessor,i->id)) { keep=1; break; }
      if (!keep && current) {
        RFMediaResult result=remove_record(lane,p);
        if (result!=RF_MEDIA_OK) return result;
        continue;
      }
    }
    p=&r->next;
  }
  return RF_MEDIA_OK;
}

/* Link only to local intent from the same guard, or a projection version
 * proved to be ours by an ACK on that lineage. Never adopt a peer version. */
static void capture_predecessor(RFMediaLane *lane,RFMediaIntent *i)
{
  const RFMediaObservation *o=&i->request.observation;
  const RFMediaIntent *previous=NULL;
  for (RFMediaRecord *p=lane->records;p;p=p->next)
    if (observation(&p->value) && same_key(&o->item,&p->value.request.observation.item))
      previous=&p->value;
  if (!previous || previous->history_epoch!=i->history_epoch) return;
  const char *basis=previous->request.observation.basis;
  int local=!strcmp(basis,o->basis);
  for (RFMediaRecord *p=lane->records;!local && p;p=p->next) {
    RFMediaIntent *ack=&p->value;
    if (observation(ack) && same_key(&o->item,&ack->request.observation.item) &&
        !strcmp(ack->request.observation.basis,basis) && !strcmp(ack->receipt,"ack") &&
        ack->history_epoch==i->history_epoch && ack->base_version+1==i->base_version) local=1;
  }
  if (local) strcpy(i->predecessor,previous->id);
}

static RFMediaResult admit_observation(Engine *e,RFMediaIntent *i)
{
  RFMediaObservation *o=&i->request.observation;
  Play *p=find_play(e,o);
  int start=o->kind==RF_MEDIA_OBS_PLAYED;
  if (start) {
    if (p) return RF_MEDIA_STALE;
    strcpy(i->wire_play_id,i->id);
  } else {
    if (!p || o->sequence<=p->sequence) return RF_MEDIA_STALE;
    strcpy(i->wire_play_id,p->wire);
    strcpy(o->basis,p->basis);
  }
  if (!rf_media_wire_basis(o->basis,&i->base_version,&i->history_epoch)) return RF_MEDIA_INVALID;
  if (start) capture_predecessor(&e->lane,i);
  /* Check canonical wire encodability now; only the predecessor version is
   * resolved later, and the resulting frozen message is then immutable. */
  char body[4097];
  i->frozen=1;
  if (!rf_media_wire_control(i,body)) return RF_MEDIA_INVALID;
  i->frozen=0;
  RFMediaResult r=rf_media_record_save(&e->lane,NULL,i);
  if (r!=RF_MEDIA_OK) return r;
  if (start) {
    p=&e->plays[e->play_next++%PLAY_CAP];
    *p=(Play){.play=o->play_id,.item=o->item};
    strcpy(p->wire,i->wire_play_id);
    strcpy(p->basis,o->basis);
  }
  p->sequence=o->sequence;
  if (o->kind==RF_MEDIA_OBS_COMPLETE) p->play=0;
  return RF_MEDIA_OK;
}

static RFMediaResult settle(Engine *e,RFMediaRecord *record)
{
  RFMediaLane *lane=&e->lane;
  RFMediaIntent i=record->value;
  if (!i.frozen) {
    if (observation(&i) && (i.predecessor[0] || i.request.observation.kind!=RF_MEDIA_OBS_PLAYED)) {
      const RFMediaIntent *previous=NULL;
      for (RFMediaRecord *p=lane->records;p!=record;p=p->next) {
        RFMediaIntent *candidate=&p->value;
        int match=i.predecessor[0] ? observation(candidate) && !strcmp(i.predecessor,candidate->id) &&
          same_key(&i.request.observation.item,&candidate->request.observation.item) : same_chain(&i,candidate);
        if (match && !strcmp(candidate->receipt,"ack")) previous=candidate;
      }
      if (!previous || previous->history_epoch!=i.history_epoch ||
          (i.predecessor[0] && previous->base_version+1<i.base_version)) {
        strcpy(i.receipt,"drop");
        RFMediaResult r=rf_media_record_save(lane,record,&i);
        if (r==RF_MEDIA_OK) r=discard_chain(e,record);
        return r==RF_MEDIA_OK ? RF_MEDIA_STALE : r;
      }
      /* wire_send validates the ACK version as exactly baseVersion + 1. */
      i.base_version=previous->base_version+1;
    }
    i.frozen=1;
    RFMediaResult r=rf_media_record_save(lane,record,&i);
    if (r!=RF_MEDIA_OK) return r;
  }
  RFMediaReceipt receipt={0};
  RFMediaResult r=rf_media_wire_send(&lane->noc,&i,&receipt);
  if (r==RF_MEDIA_OK) {
    strcpy(i.receipt,"ack");
    i.rec_job=receipt.job;
    e->need_catalog=1;
    return rf_media_record_save(lane,record,&i);
  }
  if (r==RF_MEDIA_STALE || r==RF_MEDIA_INVALID || r==RF_MEDIA_MISSING) {
    RFMediaResult saved;
    e->need_catalog=1;
    if (observation(&i)) {
      strcpy(i.receipt,"drop");
      saved=rf_media_record_save(lane,record,&i);
      if (saved==RF_MEDIA_OK) saved=discard_chain(e,record);
    } else {
      RFMediaRecord **p=&lane->records;
      while (*p!=record) p=&(*p)->next;
      saved=remove_record(lane,p);
    }
    if (saved!=RF_MEDIA_OK) return saved;
  }
  return r;
}
// @relation(RF-SW-MEDIA-HELM-029, scope=range_end)

// @relation(RF-SW-MEDIA-HELM-007, RF-SW-MEDIA-HELM-030, scope=range_start, role=Implementation)
static RFMediaResult authorize_row(Engine *e,RFMediaIntent *i)
{
  RFMediaRequest *r=&i->request;
  RFMediaTable table;
  const char *prefix;
  unsigned allowed=0;
  switch (r->action) {
    case RF_MEDIA_REFRESH:
      return r->key.id[0] || r->key.scope[0] ? RF_MEDIA_INVALID : RF_MEDIA_OK;
    case RF_MEDIA_HISTORY_CLEAR: {
      uint64_t version;
      if (r->key.id[0] || r->key.scope[0]) return RF_MEDIA_INVALID;
      return rf_media_wire_basis(r->basis,&version,&i->history_epoch) && !version ? RF_MEDIA_OK : RF_MEDIA_INVALID;
    }
    case RF_MEDIA_ACQUIRE: table=RF_MEDIA_ITEMS; prefix="ytv_"; break;
    case RF_MEDIA_ACQUIRE_PLAYLIST: table=RF_MEDIA_PLAYLISTS; prefix="ytp_"; break;
    case RF_MEDIA_REC_REMOVE: table=RF_MEDIA_REC_COPIES; prefix="ytv_"; break;
    case RF_MEDIA_HISTORY_REMOVE: table=RF_MEDIA_HISTORY; prefix="rch_"; break;
    default: table=RF_MEDIA_REC_JOBS; prefix="rcj_"; break;
  }
  if (!rf_media_wire_key(&r->key,prefix)) return RF_MEDIA_INVALID;
  RFMediaRow *row=calloc(1,sizeof *row);
  if (!row) return RF_MEDIA_NOMEM;
  RFMediaResult result=rf_media_store_get(e->lane.store,table,&r->key,row);
  if (result==RF_MEDIA_OK) {
    switch (r->action) {
      case RF_MEDIA_ACQUIRE:
        if (rf_media_can_attempt_acquisition(row->source) || row->rec_copy.bytes) allowed=BIT(ACQUIRE);
        break;
      case RF_MEDIA_ACQUIRE_PLAYLIST:
        if (row->source==RF_MEDIA_AVAILABLE) allowed=BIT(ACQUIRE_PLAYLIST);
        break;
      case RF_MEDIA_REC_REMOVE:
        if (rf_media_wire_copy_equal(&r->copy,&row->rec_copy)) allowed=BIT(REC_REMOVE);
        break;
      case RF_MEDIA_HISTORY_REMOVE: {
        uint64_t version;
        if (rf_media_wire_basis(r->basis,&version,&i->history_epoch) && !version) allowed=BIT(HISTORY_REMOVE);
        break;
      }
      default:
        switch (row->state) {
          case RF_MEDIA_JOB_QUEUED: case RF_MEDIA_JOB_ACQUIRING: case RF_MEDIA_JOB_PROCESSING:
            allowed=BIT(REC_PAUSE)|BIT(REC_CANCEL); break;
          case RF_MEDIA_JOB_PAUSED: allowed=BIT(REC_RESUME)|BIT(REC_CANCEL); break;
          case RF_MEDIA_JOB_FAILED: case RF_MEDIA_JOB_CANCELLED: allowed=BIT(REC_RETRY); break;
          default: break;
        }
        break;
    }
    if (!(allowed&RF_MEDIA_ACTION_BIT(r->action))) result=RF_MEDIA_STALE;
  }
  free(row);
  return result==RF_MEDIA_EMPTY ? RF_MEDIA_MISSING : result;
}
// @relation(RF-SW-MEDIA-HELM-007, RF-SW-MEDIA-HELM-030, scope=range_end)

static RFMediaResult stable_order(RFMediaLane *lane,char out[RF_MEDIA_ID_CAP])
{
  if (lane->order==UINT64_MAX) return RF_MEDIA_BUSY;
  time_t now=time(NULL);
  uint64_t stamp=now>0 && (uint64_t)now<=INT64_MAX/1000 ? (uint64_t)now*1000 : 0;
  lane->order=stamp>lane->order ? stamp : lane->order+1;
  snprintf(out,RF_MEDIA_ID_CAP,"%020" PRIu64,lane->order);
  return RF_MEDIA_OK;
}

static RFMediaResult admit(Engine *e,const Mail *mail,char id[RF_MEDIA_ID_CAP])
{
  RFMediaLane *lane=&e->lane;
  RFMediaAction a=mail->request.action;
  if (!rf_media_accepts(lane->access,a)) return RF_MEDIA_DENIED;
  if (rf_media_local_action(a)) {
    RFMediaResult r=rf_media_device_control(lane,&mail->request);
    return r==RF_MEDIA_OK ? compact_device(lane) : r;
  }
  RFMediaIntent i={.request=mail->request};
  RFMediaResult r=stable_order(lane,i.order);
  if (r!=RF_MEDIA_OK) return r;
  uuid(i.id);
  if (a==RF_MEDIA_SEND_OBSERVATION) return admit_observation(e,&i);
  if (a==RF_MEDIA_DEVICE_DOWNLOAD) {
    r=rf_media_device_admit(lane,&i);
    if (r==RF_MEDIA_OK && mail->request.replace_device[0]) r=compact_device(lane);
    if (r==RF_MEDIA_OK && !i.source.bytes && e->connection==RF_MEDIA_CURRENT) e->need_catalog=1;
  } else {
    r=authorize_row(e,&i);
    if (r==RF_MEDIA_OK) {
      char body[4097];
      i.frozen=1;
      if (!rf_media_wire_control(&i,body)) return RF_MEDIA_INVALID;
      r=rf_media_record_save(lane,NULL,&i);
    }
  }
  if (r==RF_MEDIA_OK) strcpy(id,i.id);
  return r;
}

static void complete(RFMediaWorker *w,const Mail *mail,RFMediaOutcome *out)
{
  out->ticket=mail->ticket;
  SDL_LockMutex(w->mutex);
  if (mail->ticket) w->outcomes[(w->out_head+w->out_count++)%MAIL_CAP]=*out;
  else if (out->result<0) { w->status.error=out->result; ++w->status.revision; }
  SDL_UnlockMutex(w->mutex);
}

static void set_access(Engine *e,RFMediaAccess access)
{
  RFMediaLane *lane=&e->lane;
  if (lane->access==access) return;
  lane->access=access;
  (void)rf_store_pref_set(&lane->db,AUTH_PREF,access==RF_ACCESS_CONFIRMED ? "ok" : "none");
  status(e,e->diagnostic);
}

typedef struct { RFMediaWorker *owner; uint64_t generation; } CatalogWalk;

static int catalog_cancelled(void *context)
{
  CatalogWalk *walk=context;
  RFMediaWorker *w=walk->owner;
  if (!active(w)) return 1;
  if (!walk->generation) return 0;
  SDL_LockMutex(w->mutex);
  int superseded=w->generation!=walk->generation || w->link_result!=RF_MEDIA_PENDING;
  SDL_UnlockMutex(w->mutex);
  return superseded;
}

static RFMediaResult catalog(Engine *e,uint64_t generation)
{
  RFMediaLane *lane=&e->lane;
  /* The catalog request itself is authenticated. Project all eligible actions
   * on the first snapshot; a network outage is not a credential rejection. */
  CatalogWalk walk={e->owner,generation};
  RFMediaResult r=catalog_cancelled(&walk) ? RF_MEDIA_BUSY : rf_media_wire_catalog(&lane->noc,lane->store,
      catalog_cancelled,&walk,NULL);
  if (r==RF_MEDIA_BUSY && catalog_cancelled(&walk)) return r;
  if (r==RF_MEDIA_OK) {
    ++e->catalog_revision;
    set_access(e,RF_ACCESS_CONFIRMED);
  }
  if (r==RF_MEDIA_DENIED) set_access(e,RF_ACCESS_REJECTED);
  e->connection=r==RF_MEDIA_OK ? RF_MEDIA_CURRENT :
    r==RF_MEDIA_UNSUPPORTED ? RF_MEDIA_REC_UNAVAILABLE : RF_MEDIA_STALE_REMOTE;
  e->diagnostic=r;
  status(e,r);
  if (r==RF_MEDIA_OK) {
    RFMediaResult cleanup=compact_device(lane);
    if (cleanup==RF_MEDIA_OK) cleanup=compact(e,1);
    if (cleanup!=RF_MEDIA_OK) status(e,cleanup);
  }
  e->need_catalog=0;
  return r;
}

static RFMediaResult resolve(Engine *e,const RFRoute *route,uint64_t generation)
{
  RFMediaKey key={0};
  RFMediaTable table;
  switch (route->kind) {
    case LINK_REC_NEWS: case LINK_REC_YOUTUBE: case LINK_REC_DOWNLOADS: case LINK_REC_HISTORY: case LINK_REC_NOW:
      return RF_MEDIA_OK;
    case LINK_REC_PLAYLIST: table=RF_MEDIA_PLAYLISTS; break;
    case LINK_REC_VIDEO: table=RF_MEDIA_ITEMS; break;
    default: return RF_MEDIA_MISSING;
  }
  if (strncmp(route->id[0],"rec",4) || !rf_media_wire_id(route->id[1],table==RF_MEDIA_ITEMS ? "ytv_" : "ytp_")) return RF_MEDIA_MISSING;
  rf_media_wire_set_key(&key,route->id[1]);
  RFMediaRow *row=calloc(1,sizeof *row);
  if (!row) return RF_MEDIA_OFFLINE;
  RFMediaResult r=e->lane.access==RF_ACCESS_CONFIRMED ? rf_media_store_get(e->lane.store,table,&key,row) : RF_MEDIA_DENIED;
  if (table==RF_MEDIA_ITEMS && r!=RF_MEDIA_OK &&
      rf_media_store_get(e->lane.store,RF_MEDIA_DEVICE_COPIES,&key,row)==RF_MEDIA_OK) r=RF_MEDIA_OK;
  if (r==RF_MEDIA_DENIED && e->lane.access==RF_ACCESS_REJECTED) { free(row); return r; }
  if (r!=RF_MEDIA_OK && active(e->owner)) {
    r=catalog(e,generation);
    if (r==RF_MEDIA_OK) r=rf_media_store_get(e->lane.store,table,&key,row);
  } else if (r!=RF_MEDIA_OK) r=RF_MEDIA_OFFLINE;
  free(row);
  return r==RF_MEDIA_OK || r==RF_MEDIA_DENIED ? r :
    r==RF_MEDIA_MISSING || r==RF_MEDIA_EMPTY ? RF_MEDIA_MISSING : RF_MEDIA_OFFLINE;
}

// @relation(RF-SW-MEDIA-HELM-002, RF-SW-MEDIA-HELM-003, scope=range_start, role=Implementation)
static RFMediaResult artwork(Engine *e,const RFMediaKey *key,unsigned char **rgba,int *width,int *height)
{
  if (!active(e->owner)) return RF_MEDIA_OFFLINE;
  if (e->lane.access!=RF_ACCESS_CONFIRMED) return RF_MEDIA_DENIED;
  char path[160];
  snprintf(path,sizeof path,"/api/rec/artwork?id=%s",key->id);
  unsigned char *bytes=malloc(RF_MEDIA_PAGE_BYTES);
  if (!bytes) return RF_MEDIA_NOMEM;
  RFNocMediaResponse response={0};
  int ok=rf_noc_media_get(&e->lane.noc,path,NULL,NULL,bytes,RF_MEDIA_PAGE_BYTES,&response,cancelled,e->owner);
  RFMediaResult r=rf_media_wire_http(ok,response.status);
  if (r==RF_MEDIA_OK) r=RF_MEDIA_CORRUPT; /* success requires a bounded, decoded raster */
  if (ok && response.status==200 && response.length<=RF_MEDIA_PAGE_BYTES) {
    char length[32]; snprintf(length,sizeof length,"%zu",response.length);
    int png=!strcmp(response.content_type,"image/png") && response.length>=8 && !memcmp(bytes,"\x89PNG\r\n\x1a\n",8);
    int jpeg=!strcmp(response.content_type,"image/jpeg") && response.length>=2 && bytes[0]==0xff && bytes[1]==0xd8;
    r=RF_MEDIA_CORRUPT;
    if ((png || jpeg) && !strcmp(length,response.content_length) &&
        rf_media_decode(bytes,response.length,512u*512u,rgba,width,height) && *width<=512 && *height<=512) r=RF_MEDIA_OK;
    if (r!=RF_MEDIA_OK) { free(*rgba); *rgba=NULL; *width=*height=0; }
  }
  free(bytes);
  return r;
}

// @relation(RF-SW-MEDIA-HELM-002, RF-SW-MEDIA-HELM-003, scope=range_end)

static RFMediaRecord *next_command(Engine *e)
{
  for (RFMediaRecord *r=e->lane.records;r;r=r->next)
    if (r->value.request.action!=RF_MEDIA_DEVICE_DOWNLOAD && !r->value.receipt[0]) return r;
  return NULL;
}

static RFMediaRecord *next_device(Engine *e)
{
  RFMediaRecord *first=NULL;
  for (RFMediaRecord *r=e->lane.records;r;r=r->next) {
    if (!rf_media_device_active(r)) continue;
    if (!first) first=r;
    if (strcmp(r->value.order,e->last_device)>0) return r;
  }
  return first;
}

static int due(uint32_t now,uint32_t at) { return SDL_TICKS_PASSED(now,at); }

static void idle(Engine *e,uint32_t ms)
{
  RFMediaWorker *w=e->owner;
  SDL_LockMutex(w->mutex);
  if (active(w) && !w->count && (!w->reconcile || !due(SDL_GetTicks(),e->reconcile_at)) &&
      w->link_result!=RF_MEDIA_PENDING && w->art_state!=1)
    SDL_CondWaitTimeout(w->wake,w->mutex,ms);
  SDL_UnlockMutex(w->mutex);
}

static void remote_step(Engine *e,int skip_idle)
{
  uint32_t now=SDL_GetTicks();
  if (due(now,e->catalog_at) || e->need_catalog) {
    RFMediaResult r=catalog(e,0);
    e->catalog_at=SDL_GetTicks()+(r==RF_MEDIA_OK && !next_device(e) ? 12000u : 1200u);
    e->work_at=SDL_GetTicks();
    return;
  }
  if (e->connection!=RF_MEDIA_CURRENT || !due(now,e->work_at)) {
    if (!skip_idle) idle(e,80);
    return;
  }
  RFMediaLane *lane=&e->lane;
  RFMediaResult r=compact(e,0);
  if (r!=RF_MEDIA_OK) { status(e,r); e->work_at=now+1200u; return; }
  if (lane->access!=RF_ACCESS_CONFIRMED) { idle(e,80); return; }
  RFMediaRecord *cmd=next_command(e);
  RFMediaRecord *device=cmd ? NULL : next_device(e);
  if (!cmd && !device) { if (!skip_idle) idle(e,200); return; }
  if (cmd) r=settle(e,cmd);
  else {
    strcpy(e->last_device,device->value.order);
    RFMediaJobState before=device->value.transfer, acquisition=device->value.acquisition;
    uint64_t offset=device->value.offset;
    r=rf_media_device_step(lane,device,&e->need_catalog);
    if (offset!=device->value.offset || before!=device->value.transfer) usage(e);
    if (r==RF_MEDIA_PENDING && acquisition==device->value.acquisition) {
      e->work_at=SDL_GetTicks()+80u;
      return;
    }
  }
  if (r==RF_MEDIA_DENIED) {
    set_access(e,RF_ACCESS_REJECTED);
    e->connection=RF_MEDIA_STALE_REMOTE;
    e->catalog_at=SDL_GetTicks()+1200u;
  } else if (r==RF_MEDIA_OFFLINE || r==RF_MEDIA_UNSUPPORTED) {
    e->connection=r==RF_MEDIA_OFFLINE ? RF_MEDIA_STALE_REMOTE : RF_MEDIA_REC_UNAVAILABLE;
    e->catalog_at=SDL_GetTicks()+1200u;
  }
  if (!cmd && (r==RF_MEDIA_STALE || r==RF_MEDIA_MISSING)) e->need_catalog=1;
  e->work_at=SDL_GetTicks()+(r==RF_MEDIA_OK ? 0u : r==RF_MEDIA_PENDING ? 80u : 800u);
  status(e,r==RF_MEDIA_PENDING || r==RF_MEDIA_BUSY ? RF_MEDIA_OK : r);
}

static RFMediaResult open_projection(Engine *e,char cached[8])
{
  RFMediaLane *lane=&e->lane;
  int rc=lane->db.db ? SQLITE_OK : rf_store_connect(&lane->db,e->owner->profile.db);
  if ((rc&255)==SQLITE_BUSY || (rc&255)==SQLITE_LOCKED) return RF_MEDIA_BUSY;
  if (rc!=SQLITE_OK) return RF_MEDIA_IO;
  if (!lane->store) {
    RFMediaResult r=rf_media_store_open(&lane->store,&lane->db,lane->disk);
    if (r!=RF_MEDIA_OK) return r;
  }
  rc=rf_store_pref_get(&lane->db,AUTH_PREF,cached,8);
  if ((rc&255)==SQLITE_BUSY || (rc&255)==SQLITE_LOCKED) return RF_MEDIA_BUSY;
  /* An absent or malformed marker has never granted control access. An
   * unread marker, however, must not expose a potentially rejected catalog. */
  if (rc!=SQLITE_OK && rc!=SQLITE_RANGE) return RF_MEDIA_IO;
  if (rc==SQLITE_RANGE) cached[0]=0;
  if (!strcmp(cached,"ok") || !strcmp(cached,"read") || !strcmp(cached,"write"))
    lane->access=RF_ACCESS_CONFIRMED;
  else if (!strcmp(cached,"none")) lane->access=RF_ACCESS_REJECTED;
  return RF_MEDIA_OK;
}

static RFMediaResult start_projection(Engine *e)
{
  RFMediaWorker *w=e->owner;
  RFMediaLane *lane=&e->lane;
  RFMediaResult r=rf_media_disk_open(&lane->disk,w->ns);
  if (r!=RF_MEDIA_OK) return r;
  char cached[8]={0};
  do {
    if (SDL_AtomicGet(&w->stopping)) return RF_MEDIA_BUSY;
    r=open_projection(e,cached);
    if (r==RF_MEDIA_BUSY) {
      SDL_LockMutex(w->mutex);
      if (w->status.error!=r) { w->status.error=r; ++w->status.revision; }
      if (!SDL_AtomicGet(&w->stopping)) SDL_CondWaitTimeout(w->wake,w->mutex,200);
      SDL_UnlockMutex(w->mutex);
    }
  } while (r==RF_MEDIA_BUSY);
  if (r!=RF_MEDIA_OK) return r;
  r=rf_media_store_intents(lane->store,load_record,lane);
  if (r==RF_MEDIA_OK) {
    e->reconcile_at=e->index_at=SDL_GetTicks();
    status(e,RF_MEDIA_OK); /* Publish cached access and readiness together. */
    if (!strcmp(cached,"read") || !strcmp(cached,"write"))
      (void)rf_store_pref_set(&lane->db,AUTH_PREF,"ok");
  }
  return r;
}

static int thread_main(void *context)
{
  RFMediaWorker *w=context;
#ifdef RF_HELM_MEDIA
  RFNocAuthWatch *watch=&w->profile.session_watch;
  if (watch->lost && !rf_noc_watch_auth(watch)) watch->lost(watch->context);
#endif
  Engine *e=calloc(1,sizeof *e);
  RFMediaResult init=RF_MEDIA_NOMEM;
  if (e) {
    e->owner=w;
    e->connection=RF_MEDIA_CONNECTING;
    RFMediaLane *lane=&e->lane;
    lane->end=&lane->records;
    lane->noc=(RFNoc){w->profile.origin,w->profile.pat,w->profile.ca};
    lane->cancelled=transfer_cancelled; lane->context=w;
    init=start_projection(e);
  }
  int ready=init==RF_MEDIA_OK;
  if (!ready) {
    SDL_LockMutex(w->mutex);
    w->status.error=init; w->status.connection=RF_MEDIA_STALE_REMOTE; ++w->status.revision;
    SDL_UnlockMutex(w->mutex);
  }
  for (;;) {
    SDL_LockMutex(w->mutex);
    int reconcile=ready && w->reconcile && due(SDL_GetTicks(),e->reconcile_at) && !SDL_AtomicGet(&w->stopping);
    if (reconcile) w->reconcile=0;
    int have_mail=w->count!=0;
    Mail mail={0};
    if (have_mail) { mail=w->mail[w->head]; w->head=(w->head+1)%MAIL_CAP; --w->count; }
    int stop=SDL_AtomicGet(&w->stopping);
    uint64_t gen=w->link_result==RF_MEDIA_PENDING ? w->generation : 0;
    RFRoute route=w->route;
    int art=!have_mail && !stop && w->art_state==1;
    RFMediaKey art_key=w->art;
    if (art) w->art_state=2;
    if (!stop && !have_mail && !reconcile && !gen && !art && (!ready || !active(w)))
      SDL_CondWaitTimeout(w->wake,w->mutex,200);
    SDL_UnlockMutex(w->mutex);
    if (reconcile) {
      RFMediaResult r=rf_media_device_reconcile(&e->lane);
      if (r!=RF_MEDIA_BUSY) {
        RFMediaResult cleanup=compact_device(&e->lane);
        if (r==RF_MEDIA_OK) r=cleanup;
      }
      SDL_LockMutex(w->mutex);
      if (r==RF_MEDIA_BUSY) { w->reconcile=1; e->reconcile_at=SDL_GetTicks()+200u; }
      w->status.device_ready=!w->reconcile && r==RF_MEDIA_OK;
      SDL_UnlockMutex(w->mutex);
      usage(e); status(e,r);
      if (r!=RF_MEDIA_BUSY) e->need_catalog=1;
    }
    if (have_mail) {
      RFMediaOutcome out={0};
#ifdef RF_HELM_MEDIA
      if (ready && mail.local_failure && !strcmp(mail.request.copy.item.scope,"podcast"))
        out.result=pod_invalidate(&e->podcasts,&e->lane,&mail.request.copy,mail.local_failure);
      else
#endif
      out.result=!ready ? init : mail.local_failure ?
        rf_media_device_invalidate(&e->lane,&mail.request.copy,mail.local_failure) : admit(e,&mail,out.intent);
      if (ready && (mail.local_failure || rf_media_local_action(mail.request.action))) {
        usage(e); status(e,out.result);
      }
      if (interrupts_transfer(mail.request.action)) SDL_AtomicAdd(&w->pending_interrupts,-1);
      complete(w,&mail,&out);
      continue;
    }
    if (stop) break;
    if (gen) {
      RFMediaResult r=ready ? resolve(e,&route,gen) : RF_MEDIA_OFFLINE;
      SDL_LockMutex(w->mutex);
      if (w->generation==gen && w->link_result==RF_MEDIA_PENDING) w->link_result=r;
      SDL_UnlockMutex(w->mutex);
    }
    if (art) {
      unsigned char *pixels=NULL; int width=0,height=0;
      RFMediaResult r=ready ? artwork(e,&art_key,&pixels,&width,&height) : init;
      if (r==RF_MEDIA_DENIED && ready) { set_access(e,RF_ACCESS_REJECTED); e->need_catalog=1; }
      SDL_LockMutex(w->mutex);
      w->rgba=pixels; w->width=width; w->height=height; w->art_result=r; w->art_state=3;
      SDL_UnlockMutex(w->mutex);
    }
    int skip_idle=0;
#ifdef RF_HELM_MEDIA
    // @relation(RF-SW-HELM-POD-002, RF-SW-REC-POD-002, scope=range_start, role=Implementation)
    if (ready) {
      int turn=!e->podcast_turn && e->connection!=RF_MEDIA_CONNECTING;
      skip_idle=(int)e->podcast_turn;
      e->podcast_turn=0;
      int rejected=0;
      int worked=pod_tick(&e->podcasts,&e->lane,active(w),turn,reconcile,&rejected);
      if (rejected) {
        set_access(e,RF_ACCESS_REJECTED);
        e->need_catalog=1;
      }
      if (e->podcasts.changed) {
        SDL_LockMutex(w->mutex);
        ++w->status.revision;
        SDL_UnlockMutex(w->mutex);
      }
      if (worked && turn && active(w)) { e->podcast_turn=1; continue; }
    }
    // @relation(RF-SW-HELM-POD-002, RF-SW-REC-POD-002, scope=range_end)
#endif
    if (ready && active(w)) {
      /* Optional maintenance must not change catalog readiness or access. */
      if (!e->indexes_done && due(SDL_GetTicks(),e->index_at)) {
        sqlite3_progress_handler(e->lane.db.db,4096,cancelled,w);
        RFMediaResult r=rf_media_store_upgrade_indexes(e->lane.store);
        sqlite3_progress_handler(e->lane.db.db,0,NULL,NULL);
        e->indexes_done=r!=RF_MEDIA_BUSY;
        e->index_at=SDL_GetTicks()+1200u;
      }
      remote_step(e,skip_idle);
    }
  }
  if (e) {
    RFMediaLane *lane=&e->lane;
#ifdef RF_HELM_MEDIA
    if (e->podcasts.schema) pod_stop(&e->podcasts,lane);
#endif
    while (lane->records) { RFMediaRecord *r=lane->records; lane->records=r->next; free(r); }
    if (lane->store) rf_media_store_close(lane->store);
    if (lane->db.db) rf_store_close(&lane->db);
    if (lane->disk) rf_media_disk_close(lane->disk);
    free(e);
  }
#ifdef RF_HELM_MEDIA
  if (watch->lost) rf_noc_watch_auth(NULL);
#endif
  SDL_AtomicSet(&w->done,1);
  return 0;
}

RFMediaResult rf_media_worker_open(RFMediaWorker **out,const RFNocProfile *profile,const char *ns)
{
  if (!out || !profile || !ns || !ns[0] || strlen(ns)>=RF_MEDIA_ID_CAP || !profile->db[0] ||
      !memchr(profile->db,0,sizeof profile->db) || !memchr(profile->origin,0,sizeof profile->origin) ||
      !memchr(profile->pat,0,sizeof profile->pat) || !memchr(profile->ca,0,sizeof profile->ca)) return RF_MEDIA_INVALID;
  *out=NULL;
  RFMediaWorker *w=calloc(1,sizeof *w);
  if (!w) return RF_MEDIA_NOMEM;
  w->mutex=SDL_CreateMutex(); w->wake=SDL_CreateCond();
  w->profile=*profile; strcpy(w->ns,ns);
  w->status.connection=RF_MEDIA_CONNECTING;
  w->reconcile=1;
  SDL_AtomicSet(&w->foreground,1);
  if (w->mutex && w->wake) w->thread=SDL_CreateThread(thread_main,"HELM media",w);
  if (!w->thread) {
    if (w->wake) SDL_DestroyCond(w->wake);
    if (w->mutex) SDL_DestroyMutex(w->mutex);
    rf_noc_profile_clear(&w->profile); free(w);
    return RF_MEDIA_IO;
  }
  *out=w;
  return RF_MEDIA_OK;
}

static int key_terminated(const RFMediaKey *key)
{
  return memchr(key->scope,0,sizeof key->scope) && memchr(key->id,0,sizeof key->id);
}

static int request_valid(const RFMediaRequest *r)
{
  return r && (unsigned)r->action<=RF_MEDIA_SEND_OBSERVATION && key_terminated(&r->key) &&
    key_terminated(&r->copy.item) && key_terminated(&r->copy.representation) &&
    memchr(r->copy.revision,0,sizeof r->copy.revision) && memchr(r->copy.mime,0,sizeof r->copy.mime) &&
    memchr(r->basis,0,sizeof r->basis) && memchr(r->retry_rec,0,sizeof r->retry_rec) &&
    memchr(r->replace_device,0,sizeof r->replace_device);
}

static RFMediaResult enqueue(RFMediaWorker *w,const RFMediaRequest *request,uint64_t *ticket,
    RFMediaResult local_failure)
{
  SDL_LockMutex(w->mutex);
  RFMediaResult r=RF_MEDIA_PENDING;
  if (SDL_AtomicGet(&w->stopping)) r=RF_MEDIA_BUSY;
  else if (w->count>=MAIL_CAP-(unsigned)!local_failure ||
      (ticket && (w->reserved==MAIL_CAP || w->ticket==UINT64_MAX))) r=RF_MEDIA_BUSY;
  else if (!local_failure && !rf_media_accepts(w->status.access,request->action)) r=RF_MEDIA_DENIED;
  else {
    unsigned pos=(w->head+w->count)%MAIL_CAP;
    /* A trailing tick is redundant only within the same play, guard and mailbox ordering barrier. */
    if (!ticket && w->count && request->observation.kind==RF_MEDIA_OBS_TICK) {
      Mail *last=&w->mail[(pos+MAIL_CAP-1)%MAIL_CAP];
      RFMediaObservation *old=&last->request.observation;
      const RFMediaObservation *next=&request->observation;
      if (!last->ticket && old->kind==RF_MEDIA_OBS_TICK && old->play_id==next->play_id && old->sequence<next->sequence &&
          same_key(&old->item,&next->item) && !strcmp(old->basis,next->basis)) {
        *old=*next;
        SDL_UnlockMutex(w->mutex);
        return r;
      }
    }
    w->mail[pos]=(Mail){.request=*request,.local_failure=local_failure};
    ++w->count;
    if (interrupts_transfer(request->action)) SDL_AtomicAdd(&w->pending_interrupts,1);
    if (ticket) { *ticket=w->mail[pos].ticket=++w->ticket; ++w->reserved; }
    SDL_CondSignal(w->wake);
  }
  if (!ticket && r<0) { w->status.error=r; ++w->status.revision; }
  SDL_UnlockMutex(w->mutex);
  return r;
}

RFMediaResult rf_media_worker_post(RFMediaWorker *w,const RFMediaRequest *r,uint64_t *ticket)
{
  if (!ticket || !w || !request_valid(r) || r->action==RF_MEDIA_SEND_OBSERVATION) return RF_MEDIA_INVALID;
  *ticket=0;
  return enqueue(w,r,ticket,RF_MEDIA_OK);
}

// @relation(RF-SW-MEDIA-HELM-027, RF-SW-MEDIA-HELM-029, scope=range_start, role=Implementation)
void rf_media_worker_capture_view(RFMediaStore *store,RFMediaObservation *event)
{
  if (event->kind!=RF_MEDIA_OBS_PLAYED) return; /* admission binds progress to the original play */
  RFMediaRow row;
  if (rf_media_store_get(store,RF_MEDIA_ITEMS,&event->item,&row)!=RF_MEDIA_OK) return;
  uint64_t base, epoch;
  if (rf_media_wire_basis(row.entry.viewing_basis,&base,&epoch))
    strcpy(event->basis,row.entry.viewing_basis);
}
// @relation(RF-SW-MEDIA-HELM-027, RF-SW-MEDIA-HELM-029, scope=range_end)

RFMediaResult rf_media_worker_observe(RFMediaWorker *w,const RFMediaObservation *o)
{
  if (!w || !o || !key_terminated(&o->item) || !rf_media_wire_key(&o->item,"ytv_") ||
      !memchr(o->basis,0,sizeof o->basis) || (unsigned)o->kind>RF_MEDIA_OBS_COMPLETE || !o->play_id || !o->sequence) return RF_MEDIA_INVALID;
  if (o->position_ms<0 && o->kind!=RF_MEDIA_OBS_PLAYED && o->kind!=RF_MEDIA_OBS_COMPLETE) return RF_MEDIA_EMPTY;
  return enqueue(w,&(RFMediaRequest){.action=RF_MEDIA_SEND_OBSERVATION,.observation=*o},NULL,RF_MEDIA_OK);
}

RFMediaResult rf_media_worker_local_failure(RFMediaWorker *w,const RFMediaCopy *copy,RFMediaResult reason)
{
  RFMediaRequest request={0};
  if (!w || !copy || (reason!=RF_MEDIA_MISSING && reason!=RF_MEDIA_CORRUPT)) return RF_MEDIA_INVALID;
  request.copy=*copy;
  if (!request_valid(&request)) return RF_MEDIA_INVALID;
#ifdef RF_HELM_MEDIA
  if (!strcmp(copy->item.scope,"podcast")) {
    if (!pod_key(copy->item.id) || !pod_key(copy->representation.id) || !pod_key(copy->revision) ||
        !pod_mime(copy->mime) || !copy->bytes || copy->bytes>POD_MAX ||
        (strcmp(copy->representation.scope,"podcast") &&
          (strcmp(copy->representation.scope,"podcast-stream") || copy->bytes>POD_STREAM_MAX))) return RF_MEDIA_INVALID;
  } else
#endif
  if (!rf_media_wire_copy(copy)) return RF_MEDIA_INVALID;
  return enqueue(w,&request,NULL,reason);
}

// @relation(RF-SW-MEDIA-HELM-006, scope=range_start, role=Implementation)
void rf_media_worker_link(RFMediaWorker *w,uint64_t generation,const RFRoute *route)
{
  if (!w) return;
  SDL_LockMutex(w->mutex);
  if (generation>=w->generation) {
    w->generation=generation;
    w->link_result=route && generation && !SDL_AtomicGet(&w->stopping) ? RF_MEDIA_PENDING : RF_MEDIA_STALE;
    if (route) w->route=*route;
    SDL_CondSignal(w->wake);
  }
  SDL_UnlockMutex(w->mutex);
}

RFMediaResult rf_media_worker_link_result(RFMediaWorker *w,uint64_t generation)
{
  if (!w) return RF_MEDIA_INVALID;
  SDL_LockMutex(w->mutex);
  RFMediaResult r=generation && w->generation==generation ? w->link_result : RF_MEDIA_STALE;
  SDL_UnlockMutex(w->mutex);
  return r;
}
// @relation(RF-SW-MEDIA-HELM-006, scope=range_end)

void rf_media_worker_foreground(RFMediaWorker *w,int foreground)
{
  if (!w) return;
  SDL_LockMutex(w->mutex);
  SDL_AtomicSet(&w->foreground,!!foreground);
  if (foreground) {
    w->reconcile=1;
    w->status.device_ready=0;
  }
  SDL_CondSignal(w->wake);
  SDL_UnlockMutex(w->mutex);
}

RFMediaWorkerStatus rf_media_worker_status(RFMediaWorker *w)
{
  if (!w) return (RFMediaWorkerStatus){.error=RF_MEDIA_INVALID};
  SDL_LockMutex(w->mutex);
  RFMediaWorkerStatus s=w->status;
  SDL_UnlockMutex(w->mutex);
  return s;
}

RFMediaResult rf_media_worker_take(RFMediaWorker *w,RFMediaOutcome *out)
{
  if (!w || !out) return RF_MEDIA_INVALID;
  SDL_LockMutex(w->mutex);
  RFMediaResult r=RF_MEDIA_EMPTY;
  if (w->out_count) {
    *out=w->outcomes[w->out_head]; w->out_head=(w->out_head+1)%MAIL_CAP;
    --w->out_count; --w->reserved;
    r=RF_MEDIA_OK;
  }
  SDL_UnlockMutex(w->mutex);
  return r;
}

RFMediaResult rf_media_worker_artwork(RFMediaWorker *w,const RFMediaKey *key)
{
  if (!w || !key || !key_terminated(key) || !rf_media_wire_key(key,"rca_")) return RF_MEDIA_INVALID;
  SDL_LockMutex(w->mutex);
  RFMediaResult r=RF_MEDIA_PENDING;
  if (!active(w)) r=RF_MEDIA_BUSY;
  else if (w->status.access!=RF_ACCESS_CONFIRMED) r=RF_MEDIA_DENIED;
  else if (w->art_state) r=same_key(&w->art,key) ? RF_MEDIA_PENDING : RF_MEDIA_BUSY;
  else { w->art=*key; w->art_state=1; SDL_CondSignal(w->wake); }
  SDL_UnlockMutex(w->mutex);
  return r;
}

RFMediaResult rf_media_worker_artwork_take(RFMediaWorker *w,RFMediaKey *key,unsigned char **rgba,
    int *width,int *height,RFMediaResult *result)
{
  if (!w || !key || !rgba || !width || !height || !result) return RF_MEDIA_INVALID;
  SDL_LockMutex(w->mutex);
  RFMediaResult r=RF_MEDIA_EMPTY;
  if (w->art_state==3) {
    *key=w->art; *rgba=w->rgba; *width=w->width; *height=w->height; *result=w->art_result;
    w->rgba=NULL; w->art_state=0; r=RF_MEDIA_OK;
  }
  SDL_UnlockMutex(w->mutex);
  return r;
}

void rf_media_worker_stop(RFMediaWorker *w)
{
  if (!w) return;
  SDL_LockMutex(w->mutex);
  SDL_AtomicSet(&w->stopping,1);
  w->link_result=RF_MEDIA_STALE;
  SDL_CondSignal(w->wake);
  SDL_UnlockMutex(w->mutex);
}

RFMediaResult rf_media_worker_close(RFMediaWorker *w)
{
  if (!w) return RF_MEDIA_INVALID;
  rf_media_worker_stop(w);
  if (!SDL_AtomicGet(&w->done)) return RF_MEDIA_PENDING;
  SDL_WaitThread(w->thread,NULL);
  SDL_DestroyCond(w->wake); SDL_DestroyMutex(w->mutex);
  rf_noc_profile_clear(&w->profile); free(w->rgba); free(w);
  return RF_MEDIA_OK;
}
